<?php
// Finds TP-Link devices on the local network the way python-kasa's discovery
// does, without python-kasa:
//  - UDP 9999: legacy Kasa devices answer an XOR-"encrypted" get_sysinfo.
//  - UDP 20002 (and 20004): Tapo and newer Kasa devices answer a TDP probe
//    with their model, type, MAC and which local protocol they speak.
//
// On top of the broadcast it can:
//  - sweep: send the same probes to every address in a range, one by one.
//    Mesh Wi-Fi, "broadcast to unicast" AP settings and VLANs often drop
//    broadcasts; a unicast probe still gets through (and across a router).
//  - look up names: Tapo/KLAP devices don't say their name in the TDP reply,
//    so log in to each one over KLAP (with the saved Kasa/Tapo account, or the
//    factory defaults) and ask, as the Kasa/Tapo app does. This also gives the
//    outlet count of KLAP power strips.
// Needs PHP's sockets extension (part of php-common on Debian/FPP); the name
// lookup also needs the openssl extension.

function tplinkXorEncrypt($plain) {
    $key = 171;
    $out = '';
    for ($i = 0; $i < strlen($plain); $i++) {
        $key = $key ^ ord($plain[$i]);
        $out .= chr($key);
    }
    return $out;
}

function tplinkXorDecrypt($cipher) {
    $key = 171;
    $out = '';
    for ($i = 0; $i < strlen($cipher); $i++) {
        $c = ord($cipher[$i]);
        $out .= chr($key ^ $c);
        $key = $c;
    }
    return $out;
}

// The TDP probe python-kasa sends on 20002: a 16-byte header (version 2,
// op 1, flags 17, random serial, CRC32 over the whole packet) and a JSON body
// carrying an RSA public key. Newer firmware ignores probes without the key;
// if PHP cannot make one, fall back to the bare probe older firmware accepts.
function tplinkTdpProbe() {
    $body = '';
    if (function_exists('openssl_pkey_new')) {
        $key = @openssl_pkey_new(array('private_key_bits' => 2048, 'private_key_type' => OPENSSL_KEYTYPE_RSA));
        if ($key !== false) {
            $details = openssl_pkey_get_details($key);
            if ($details !== false && isset($details['key'])) {
                $body = json_encode(array('params' => array('rsa_key' => $details['key'])), JSON_UNESCAPED_SLASHES);
            }
        }
    }
    if ($body === '') {
        return hex2bin('020000010000000000000000463cb5d3');
    }
    $header = pack('CCnnCCNN', 2, 0, 1, strlen($body), 17, 0, random_int(0, 0x7fffffff), 0x5A6B7C8D);
    $packet = $header . $body;
    $crc = pack('N', crc32($packet));
    return substr($packet, 0, 12) . $crc . substr($packet, 16);
}

// Every IPv4 interface of this box (not loopback) as array(ip, netmask).
function tplinkLocalNetworks() {
    $nets = array();
    if (function_exists('net_get_interfaces')) {
        foreach (net_get_interfaces() as $name => $iface) {
            if (!isset($iface['unicast'])) {
                continue;
            }
            foreach ($iface['unicast'] as $addr) {
                if (!isset($addr['family']) || $addr['family'] != AF_INET || empty($addr['netmask'])) {
                    continue;
                }
                $ip = ip2long($addr['address']);
                $mask = ip2long($addr['netmask']);
                if ($ip === false || $mask === false || ($ip & 0xff000000) == 0x7f000000) {
                    continue;
                }
                $nets[] = array($ip, $mask);
            }
        }
    }
    return $nets;
}

// The broadcast address of every IPv4 interface, plus 255.255.255.255, so a
// box with both wired and Wi-Fi networks asks on each of them.
function tplinkBroadcastTargets() {
    $targets = array('255.255.255.255');
    foreach (tplinkLocalNetworks() as $net) {
        $targets[] = long2ip(($net[0] & $net[1]) | (~$net[1] & 0xffffffff));
    }
    return array_values(array_unique($targets));
}

// The most addresses one sweep will probe, so a typo like /8 can't flood the
// network: 4096 is a /20.
define('TPLINK_SWEEP_MAX', 4096);

// Turns "192.168.1.0/24, 10.0.0.20-10.0.0.80, 10.0.5.7" into a list of host
// addresses. Network and broadcast addresses of a CIDR range are left out.
// Returns array('hosts' => [...], 'error' => '' or why something was skipped).
function tplinkParseRanges($text) {
    $hosts = array();
    $errors = array();
    foreach (preg_split('/[\s,;]+/', trim((string)$text), -1, PREG_SPLIT_NO_EMPTY) as $part) {
        $first = $last = false;
        if (preg_match('#^(\d+\.\d+\.\d+\.\d+)/(\d{1,2})$#', $part, $m)) {
            $base = ip2long($m[1]);
            $bits = (int)$m[2];
            if ($base !== false && $bits >= 8 && $bits <= 32) {
                $mask = $bits == 32 ? 0xffffffff : (~((1 << (32 - $bits)) - 1) & 0xffffffff);
                $net = $base & $mask;
                $bcast = $net | (~$mask & 0xffffffff);
                if ($bits >= 31) {
                    $first = $net;
                    $last = $bcast;
                } else {
                    $first = $net + 1;
                    $last = $bcast - 1;
                }
            }
        } elseif (preg_match('#^(\d+\.\d+\.\d+\.\d+)\s*-\s*(\d+\.\d+\.\d+\.\d+|\d+)$#', $part, $m)) {
            $first = ip2long($m[1]);
            // "10.0.0.20-80" means the same /24 up to .80.
            $last = strpos($m[2], '.') === false ? ($first === false ? false : (($first & 0xffffff00) | ((int)$m[2] & 0xff))) : ip2long($m[2]);
        } elseif (ip2long($part) !== false && preg_match('#^\d+\.\d+\.\d+\.\d+$#', $part)) {
            $first = $last = ip2long($part);
        }
        if ($first === false || $last === false || $last < $first) {
            $errors[] = "'$part' is not an address, a range like 192.168.1.20-192.168.1.80, or a subnet like 192.168.1.0/24";
            continue;
        }
        if (count($hosts) + ($last - $first + 1) > TPLINK_SWEEP_MAX) {
            $errors[] = "'$part' has too many addresses; a scan covers at most " . TPLINK_SWEEP_MAX . " (a /20)";
            continue;
        }
        for ($a = $first; $a <= $last; $a++) {
            $hosts[] = long2ip($a);
        }
    }
    return array('hosts' => array_values(array_unique($hosts)), 'error' => implode('; ', $errors));
}

// The addresses of this box's own networks, for a sweep with no range given.
// Networks bigger than a /22 are cut to the /24 around this box's address,
// which is where home routers put their DHCP pool.
function tplinkLocalSweepHosts() {
    $hosts = array();
    foreach (tplinkLocalNetworks() as $net) {
        list($ip, $mask) = $net;
        $size = (~$mask & 0xffffffff) + 1;
        if ($size > 1024) {
            $mask = 0xffffff00;
        }
        $bits = substr_count(decbin($mask), '1');
        $r = tplinkParseRanges(long2ip($ip & $mask) . '/' . $bits);
        foreach ($r['hosts'] as $h) {
            if ($h !== long2ip($ip)) {
                $hosts[] = $h;
            }
        }
    }
    return array_values(array_unique($hosts));
}

// What to choose as Device Type in the plugin for a discovered device.
function tplinkSuggestType($family, $encrypt, $deviceType) {
    if ($family == 'legacy') {
        return (stripos($deviceType, 'BULB') !== false) ? 'TPLink Light' : 'TPLink Switch/Plug';
    }
    if (strtoupper($encrypt) == 'AES') {
        return 'Not supported (old firmware - update it in the Tapo app)';
    }
    if (strpos($deviceType, 'IOT.') === 0) {
        // A Kasa device whose firmware moved its old commands onto KLAP; the
        // TPLink types notice the closed port 9999 and switch over by themselves.
        return (stripos($deviceType, 'BULB') !== false) ? 'TPLink Light' : 'TPLink Switch/Plug';
    }
    if (strpos($deviceType, 'BULB') !== false) {
        return 'KasaKLAP Light';
    }
    if (strpos($deviceType, 'PLUG') !== false || strpos($deviceType, 'SWITCH') !== false) {
        return 'KasaKLAP Switch';
    }
    return 'Not supported (' . $deviceType . ')';
}

// The plugin's devicetype value (as in plugin.tplink.json) for a suggestion
// from tplinkSuggestType(), or "" when the plugin can't drive the device.
function tplinkTypeCode($suggestion) {
    $codes = array(
        'TPLink Light' => 'light',
        'TPLink Switch/Plug' => 'switch',
        'KasaKLAP Light' => 'kasaklaplight',
        'KasaKLAP Switch' => 'kasaklapswitch',
    );
    return isset($codes[$suggestion]) ? $codes[$suggestion] : '';
}

// A MAC as 12 upper-case hex digits, whatever separators it came with, so
// "aa-bb-cc-00-00-01", "AA:BB:CC:00:00:01" and "aabbcc000001" compare equal.
function tplinkNormalizeMac($mac) {
    $hex = strtoupper(preg_replace('/[^0-9A-Fa-f]/', '', (string)$mac));
    return strlen($hex) == 12 ? $hex : '';
}

// "AABBCC000001" -> "AA:BB:CC:00:00:01", for display and the config file.
function tplinkFormatMac($mac) {
    $n = tplinkNormalizeMac($mac);
    return $n === '' ? '' : implode(':', str_split($n, 2));
}

// Reads one discovery reply. Returns the device, or null if it isn't one.
function tplinkParseReply($data, $from, $fromPort, $ports) {
    if (in_array($fromPort, $ports['legacy'])) {
        $info = json_decode(tplinkXorDecrypt($data), true);
        $sys = isset($info['system']['get_sysinfo']) ? $info['system']['get_sysinfo'] : null;
        if (!is_array($sys)) {
            return null;
        }
        $type = isset($sys['mic_type']) ? $sys['mic_type'] : (isset($sys['type']) ? $sys['type'] : '');
        $children = array();
        if (isset($sys['children']) && is_array($sys['children'])) {
            foreach ($sys['children'] as $c) {
                $children[] = isset($c['alias']) ? (string)$c['alias'] : '';
            }
        }
        $dev = array(
            'ip' => $from,
            'name' => isset($sys['alias']) ? $sys['alias'] : '',
            'model' => isset($sys['model']) ? $sys['model'] : '',
            'type' => $type,
            'mac' => tplinkFormatMac(isset($sys['mac']) ? $sys['mac'] : (isset($sys['mic_mac']) ? $sys['mic_mac'] : '')),
            'protocol' => 'Kasa (port 9999)',
            'outlets' => count($children),
            'outletNames' => $children,
            'suggest' => tplinkSuggestType('legacy', '', $type),
        );
    } elseif (in_array($fromPort, $ports['tdp']) && strlen($data) > 16) {
        $info = json_decode(substr($data, 16), true);
        $r = isset($info['result']) ? $info['result'] : null;
        if (!is_array($r) || !isset($r['device_type'])) {
            return null;
        }
        $schm = isset($r['mgt_encrypt_schm']) && is_array($r['mgt_encrypt_schm']) ? $r['mgt_encrypt_schm'] : array();
        $enc = isset($schm['encrypt_type']) ? $schm['encrypt_type'] : '';
        $dev = array(
            // A device's own idea of its address loses to where the reply
            // came from, unless that was a broadcast relay.
            'ip' => $from,
            'name' => '',
            'model' => isset($r['device_model']) ? $r['device_model'] : '',
            'type' => $r['device_type'],
            'mac' => tplinkFormatMac(isset($r['mac']) ? $r['mac'] : ''),
            'protocol' => $enc != '' ? $enc : 'unknown',
            'httpPort' => isset($schm['http_port']) ? (int)$schm['http_port'] : 80,
            'outlets' => 0,
            'outletNames' => array(),
            'suggest' => tplinkSuggestType('tdp', $enc, $r['device_type']),
        );
    } else {
        return null;
    }
    $dev['code'] = tplinkTypeCode($dev['suggest']);
    return $dev;
}

// Broadcasts the probes a few times over `$seconds` and returns what answered,
// keyed by IP. `$targets` and `$ports` can be overridden for testing.
// `$sweepHosts` are addresses to probe one by one as well (see above).
function tplinkDiscover($seconds = 3.0, $targets = null, $ports = null, $sweepHosts = array()) {
    if ($targets === null) {
        $targets = tplinkBroadcastTargets();
    }
    if ($ports === null) {
        $ports = array('legacy' => array(9999), 'tdp' => array(20002, 20004));
    }
    $sock = @socket_create(AF_INET, SOCK_DGRAM, SOL_UDP);
    if ($sock === false) {
        return array('error' => 'could not open a UDP socket: ' . socket_strerror(socket_last_error()));
    }
    socket_set_option($sock, SOL_SOCKET, SO_BROADCAST, 1);
    // Room for a burst of replies while a sweep is still sending.
    @socket_set_option($sock, SOL_SOCKET, SO_RCVBUF, 1 << 20);
    socket_set_nonblock($sock);

    $legacyProbe = tplinkXorEncrypt('{"system":{"get_sysinfo":{}}}');
    $tdpProbe = tplinkTdpProbe();

    // Each round sends to the broadcast targets, then works through the sweep
    // a slice at a time between reads, so replies are drained as they come.
    $rounds = 3;
    $queue = array();
    $found = array();
    $start = microtime(true);
    $deadline = $start + $seconds;
    $round = 0;
    $nextRound = $start;
    while (true) {
        $now = microtime(true);
        if ($round < $rounds && $now >= $nextRound && count($queue) == 0) {
            $queue = array_merge($targets, $sweepHosts);
            $round++;
            $nextRound = $now + $seconds / $rounds;
        }
        if (count($queue) == 0 && $now >= $deadline) {
            break;
        }
        // 32 addresses per slice; at ~0.5 KB per probe that's about 6 Mbit/s
        // while sweeping, which no home network notices.
        foreach (array_splice($queue, 0, 32) as $t) {
            foreach ($ports['legacy'] as $p) {
                @socket_sendto($sock, $legacyProbe, strlen($legacyProbe), 0, $t, $p);
            }
            foreach ($ports['tdp'] as $p) {
                @socket_sendto($sock, $tdpProbe, strlen($tdpProbe), 0, $t, $p);
            }
        }
        $read = array($sock);
        $write = null;
        $except = null;
        if (@socket_select($read, $write, $except, 0, count($queue) > 0 ? 2000 : 100000) < 1) {
            continue;
        }
        $data = '';
        $from = '';
        $fromPort = 0;
        while (@socket_recvfrom($sock, $data, 65535, 0, $from, $fromPort) > 0) {
            $dev = tplinkParseReply($data, $from, $fromPort, $ports);
            if ($dev === null) {
                continue;
            }
            if (!isset($found[$dev['ip']])) {
                $found[$dev['ip']] = $dev;
            } elseif ($dev['protocol'] == 'Kasa (port 9999)') {
                // A legacy reply carries the name; keep what TDP added.
                $keep = $found[$dev['ip']];
                $found[$dev['ip']] = $dev;
                if ($dev['mac'] == '' && $keep['mac'] != '') {
                    $found[$dev['ip']]['mac'] = $keep['mac'];
                }
            }
        }
    }
    socket_close($sock);
    ksort($found, SORT_NATURAL);
    return $found;
}

// ---------------------------------------------------------------------------
// KLAP, just enough to log in and ask a device for its name.
// Byte for byte the same as src/core/Klap.cpp and python-kasa's klaptransport.

// The auth hash candidates to try, in python-kasa's order: the saved account,
// then the Tapo and Kasa factory defaults, then a blank account. Each is
// array(version, raw hash, is the saved account). `$saved` is the plugin's settings array
// (TapoAuthV1/TapoAuthV2, base64).
function tplinkKlapCandidates($saved) {
    $out = array();
    foreach (array(2 => 'TapoAuthV2', 1 => 'TapoAuthV1') as $v => $k) {
        if (isset($saved[$k]) && $saved[$k] !== '') {
            $raw = base64_decode($saved[$k], true);
            if ($raw !== false && $raw !== '') {
                $out[] = array($v, $raw, true);
            }
        }
    }
    foreach (array(array('test@tp-link.net', 'test'), array('kasa@tp-link.net', 'kasaSetup'), array('', '')) as $c) {
        $out[] = array(2, hash('sha256', sha1($c[0], true) . sha1($c[1], true), true), false);
        $out[] = array(1, md5(md5($c[0], true) . md5($c[1], true), true), false);
    }
    return $out;
}

function tplinkKlapHandshake1Hash($v, $local, $remote, $auth) {
    return $v == 2 ? hash('sha256', $local . $remote . $auth, true) : hash('sha256', $local . $auth, true);
}

function tplinkKlapHandshake2Hash($v, $local, $remote, $auth) {
    return $v == 2 ? hash('sha256', $remote . $local . $auth, true) : hash('sha256', $remote . $auth, true);
}

// One HTTP/1.1 POST without curl, so it works on any PHP. Returns
// array(status, body, cookie) or false.
function tplinkHttpPost($ip, $port, $path, $body, $cookie, $timeout) {
    $fp = @fsockopen($ip, $port, $errno, $errstr, $timeout);
    if ($fp === false) {
        return false;
    }
    stream_set_timeout($fp, (int)ceil($timeout));
    $req = "POST $path HTTP/1.1\r\nHost: $ip\r\nAccept: */*\r\nConnection: close\r\n" .
           "Content-Type: application/octet-stream\r\nContent-Length: " . strlen($body) . "\r\n";
    if ($cookie !== '') {
        $req .= "Cookie: $cookie\r\n";
    }
    fwrite($fp, $req . "\r\n" . $body);
    $raw = '';
    $until = microtime(true) + $timeout;
    while (!feof($fp) && microtime(true) < $until) {
        $chunk = fread($fp, 8192);
        if ($chunk === false) {
            break;
        }
        $raw .= $chunk;
        $meta = stream_get_meta_data($fp);
        if ($meta['timed_out']) {
            break;
        }
    }
    fclose($fp);
    $split = strpos($raw, "\r\n\r\n");
    if ($split === false || !preg_match('#^HTTP/\d\.\d (\d{3})#', $raw, $m)) {
        return false;
    }
    $head = substr($raw, 0, $split);
    $rest = substr($raw, $split + 4);
    $status = (int)$m[1];
    $cookieOut = '';
    if (preg_match('/^Set-Cookie:\s*(TP_SESSIONID=[^;\r\n]*)/mi', $head, $c)) {
        $cookieOut = $c[1];
    }
    if (preg_match('/^Transfer-Encoding:\s*chunked/mi', $head)) {
        $decoded = '';
        while (($eol = strpos($rest, "\r\n")) !== false) {
            $len = hexdec(trim(substr($rest, 0, $eol)));
            if ($len == 0) {
                break;
            }
            $decoded .= substr($rest, $eol + 2, $len);
            $rest = substr($rest, $eol + 2 + $len + 2);
        }
        $rest = $decoded;
    } elseif (preg_match('/^Content-Length:\s*(\d+)/mi', $head, $l)) {
        $rest = substr($rest, 0, (int)$l[1]);
    }
    return array($status, $rest, $cookieOut);
}

// Logs in to a KLAP device and sends each request in `$requests` (JSON text)
// on the same session. Returns array('ok' => bool, 'replies' => [decoded JSON
// or null, ...], 'error' => text, 'account' => 'saved'|'default').
function tplinkKlapQuery($ip, $port, $candidates, $requests, $timeout = 2.0) {
    if (!function_exists('openssl_encrypt')) {
        return array('ok' => false, 'replies' => array(), 'error' => 'PHP has no openssl extension');
    }
    $local = random_bytes(16);
    $r1 = tplinkHttpPost($ip, $port, '/app/handshake1', $local, '', $timeout);
    if ($r1 === false) {
        return array('ok' => false, 'replies' => array(), 'error' => 'no answer on port ' . $port);
    }
    if ($r1[0] != 200 || strlen($r1[1]) != 48) {
        return array('ok' => false, 'replies' => array(), 'error' => 'handshake1 got HTTP ' . $r1[0]);
    }
    $remote = substr($r1[1], 0, 16);
    $server = substr($r1[1], 16);
    $auth = null;
    $v = 2;
    $which = 'saved';
    foreach ($candidates as $c) {
        if (hash_equals(tplinkKlapHandshake1Hash($c[0], $local, $remote, $c[1]), $server)) {
            $v = $c[0];
            $auth = $c[1];
            $which = $c[2] ? 'saved' : 'default';
            break;
        }
    }
    if ($auth === null) {
        return array('ok' => false, 'replies' => array(),
                     'error' => 'the device did not accept the saved Kasa/Tapo account');
    }
    $r2 = tplinkHttpPost($ip, $port, '/app/handshake2', tplinkKlapHandshake2Hash($v, $local, $remote, $auth), $r1[2], $timeout);
    if ($r2 === false || $r2[0] != 200) {
        return array('ok' => false, 'replies' => array(), 'error' => 'handshake2 failed');
    }

    $key = substr(hash('sha256', 'lsk' . $local . $remote . $auth, true), 0, 16);
    $ivFull = hash('sha256', 'iv' . $local . $remote . $auth, true);
    $iv = substr($ivFull, 0, 12);
    $seq = unpack('N', substr($ivFull, 28, 4))[1];
    $sig = substr(hash('sha256', 'ldk' . $local . $remote . $auth, true), 0, 28);

    $replies = array();
    foreach ($requests as $json) {
        $seq = ($seq + 1) & 0xffffffff;
        $seqBytes = pack('N', $seq);
        $signed = $seq >= 0x80000000 ? $seq - 0x100000000 : $seq;
        $cipher = openssl_encrypt($json, 'aes-128-cbc', $key, OPENSSL_RAW_DATA, $iv . $seqBytes);
        $payload = hash('sha256', $sig . $seqBytes . $cipher, true) . $cipher;
        $r = tplinkHttpPost($ip, $port, '/app/request?seq=' . $signed, $payload, $r1[2], $timeout);
        if ($r === false || $r[0] != 200 || strlen($r[1]) <= 32) {
            $replies[] = null;
            continue;
        }
        $plain = openssl_decrypt(substr($r[1], 32), 'aes-128-cbc', $key, OPENSSL_RAW_DATA, $iv . $seqBytes);
        $replies[] = $plain === false ? null : json_decode($plain, true);
    }
    return array('ok' => true, 'replies' => $replies, 'error' => '', 'account' => $which);
}

// Fills in the name (and a strip's outlets) of every KLAP device in `$found`
// by logging in to it. Devices are asked one after another with a short
// timeout, so one that doesn't answer costs at most `$timeout`.
// `$saved` is the plugin settings array with TapoAuthV1/TapoAuthV2.
function tplinkLookupNames(&$found, $saved, $timeout = 2.0) {
    $candidates = tplinkKlapCandidates($saved);
    foreach ($found as $ip => $d) {
        if ($d['protocol'] != 'KLAP') {
            continue;
        }
        $port = isset($d['httpPort']) && $d['httpPort'] > 0 ? $d['httpPort'] : 80;
        if (strpos($d['type'], 'IOT.') === 0) {
            // A Kasa device on KLAP still speaks the old command set.
            $q = tplinkKlapQuery($ip, $port, $candidates, array('{"system":{"get_sysinfo":{}}}'), $timeout);
            $sys = $q['ok'] && isset($q['replies'][0]['system']['get_sysinfo']) ? $q['replies'][0]['system']['get_sysinfo'] : null;
            if (is_array($sys)) {
                $found[$ip]['name'] = isset($sys['alias']) ? (string)$sys['alias'] : '';
                if (isset($sys['children']) && is_array($sys['children'])) {
                    $found[$ip]['outlets'] = count($sys['children']);
                    $found[$ip]['outletNames'] = array_map(function ($c) {
                        return isset($c['alias']) ? (string)$c['alias'] : '';
                    }, $sys['children']);
                }
            }
        } else {
            $q = tplinkKlapQuery($ip, $port, $candidates,
                                 array('{"method":"get_device_info"}', '{"method":"get_child_device_list"}'), $timeout);
            $info = $q['ok'] && isset($q['replies'][0]['result']) ? $q['replies'][0]['result'] : null;
            if (is_array($info)) {
                $name = isset($info['nickname']) ? base64_decode($info['nickname'], true) : false;
                $found[$ip]['name'] = $name === false ? '' : $name;
            }
            $kids = $q['ok'] && isset($q['replies'][1]['result']['child_device_list']) ? $q['replies'][1]['result']['child_device_list'] : null;
            if (is_array($kids) && count($kids) > 0) {
                usort($kids, function ($a, $b) {
                    return (isset($a['position']) ? $a['position'] : 0) - (isset($b['position']) ? $b['position'] : 0);
                });
                $found[$ip]['outlets'] = count($kids);
                $found[$ip]['outletNames'] = array_map(function ($c) {
                    $n = isset($c['nickname']) ? base64_decode($c['nickname'], true) : false;
                    return $n === false ? '' : $n;
                }, $kids);
            }
        }
        if (!$q['ok']) {
            $found[$ip]['note'] = 'Name unknown: ' . $q['error'];
        } elseif (isset($q['account']) && $q['account'] == 'default') {
            $found[$ip]['note'] = 'Still on the factory account';
        }
    }
}

// Compares what was found with what is configured (plugin.tplink.json's
// entries). For each found device, sets:
//   'entries' - entries to add (one per outlet for a strip), not yet configured
//   'moved'   - configured entries with this device's MAC but another IP
//   'learn'   - configured entries at this IP that don't have its MAC yet
function tplinkMatchConfig(&$found, $config) {
    if (!is_array($config)) {
        $config = array();
    }
    $byIp = array();
    foreach ($config as $i => $e) {
        if (is_array($e) && isset($e['ip'])) {
            $byIp[$e['ip'] . '|' . (isset($e['plugnumber']) ? intval($e['plugnumber']) : 0)] = $i;
        }
    }
    foreach ($found as $ip => $d) {
        $mac = tplinkNormalizeMac($d['mac']);
        $moved = array();
        $learn = array();
        foreach ($config as $i => $e) {
            if (!is_array($e) || !isset($e['ip'])) {
                continue;
            }
            $emac = tplinkNormalizeMac(isset($e['mac']) ? $e['mac'] : '');
            if ($mac !== '' && $emac === $mac && $e['ip'] !== $ip) {
                $moved[] = array('ip' => $e['ip'], 'plugnumber' => isset($e['plugnumber']) ? intval($e['plugnumber']) : 0);
            } elseif ($e['ip'] === $ip && $mac !== '' && $emac === '') {
                $learn[] = array('ip' => $e['ip'], 'plugnumber' => isset($e['plugnumber']) ? intval($e['plugnumber']) : 0);
            }
        }
        $entries = array();
        if ($d['code'] != '' && count($moved) == 0) {
            $strip = $d['outlets'] > 0 && ($d['code'] == 'switch' || $d['code'] == 'kasaklapswitch');
            $plugs = $strip ? range(1, $d['outlets']) : array(0);
            foreach ($plugs as $plug) {
                if (!isset($byIp[$ip . '|' . $plug])) {
                    $name = $strip && isset($d['outletNames'][$plug - 1]) && $d['outletNames'][$plug - 1] !== '' ? $d['outletNames'][$plug - 1] : $d['name'];
                    $entries[] = array('ip' => $ip, 'startchannel' => 0, 'devicetype' => $d['code'], 'plugnumber' => $plug,
                                       'mac' => tplinkFormatMac($d['mac']), 'name' => $name);
                }
            }
        }
        $found[$ip]['entries'] = $entries;
        $found[$ip]['moved'] = $moved;
        $found[$ip]['learn'] = $learn;
        $found[$ip]['configured'] = count($entries) == 0 && count($moved) == 0 && $d['code'] != '';
    }
}

// Configured entries that nothing answered for, so the page can say so.
function tplinkMissingEntries($found, $config) {
    $seenIps = array();
    $seenMacs = array();
    foreach ($found as $ip => $d) {
        $seenIps[$ip] = true;
        if (tplinkNormalizeMac($d['mac']) !== '') {
            $seenMacs[tplinkNormalizeMac($d['mac'])] = true;
        }
    }
    $missing = array();
    foreach (is_array($config) ? $config : array() as $e) {
        if (!is_array($e) || !isset($e['ip']) || $e['ip'] === '') {
            continue;
        }
        $mac = tplinkNormalizeMac(isset($e['mac']) ? $e['mac'] : '');
        if (!isset($seenIps[$e['ip']]) && ($mac === '' || !isset($seenMacs[$mac]))) {
            $missing[] = $e;
        }
    }
    return $missing;
}
