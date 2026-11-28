<?php
// Runs tplinkDiscover() against fake_discovery.py on 127.0.0.1, and the KLAP
// name lookup against fake_tapo.py when its port is given.
// Usage: php test_discovery.php LEGACY_PORT TDP_PORT [TAPO_HTTP_PORT]
require __DIR__ . "/../discover_common.php";
$failures = 0;
function check($cond, $what) { global $failures; if (!$cond) { $failures++; fwrite(STDERR, "  FAIL $what\n"); } }

echo "discovery finds legacy Kasa and Tapo devices\n";
$legacyPort = (int)$argv[1];
$tdpPort = (int)$argv[2];
// Both fakes share 127.0.0.1, so ask them one at a time and check each.
$kasa = tplinkDiscover(1.0, array('127.0.0.1'), array('legacy' => array($legacyPort), 'tdp' => array()));
check(isset($kasa['127.0.0.1']), "legacy device found");
$d = $kasa['127.0.0.1'];
check($d['name'] == 'Porch Strip' && $d['model'] == 'HS300(US)' && $d['outlets'] == 3, "legacy fields");
check($d['outletNames'] == array('Tree', 'Wreath', ''), "legacy outlet names");
check($d['mac'] == 'AA:BB:CC:00:00:01', "legacy MAC formatted");
check($d['suggest'] == 'TPLink Switch/Plug', "legacy suggestion");
check($d['code'] == 'switch', "legacy devicetype code");

$tapo = tplinkDiscover(1.0, array('127.0.0.1'), array('legacy' => array(), 'tdp' => array($tdpPort)));
check(isset($tapo['127.0.0.1']), "Tapo device found");
$d = $tapo['127.0.0.1'];
check($d['model'] == 'P110(US)' && $d['type'] == 'SMART.TAPOPLUG' && $d['protocol'] == 'KLAP', "Tapo fields");
check($d['mac'] == 'AA:BB:CC:00:00:02', "TDP MAC formatted from dashes");
check($d['httpPort'] == 80, "TDP http port");
check($d['suggest'] == 'KasaKLAP Switch', "Tapo suggestion");
check($d['code'] == 'kasaklapswitch', "Tapo devicetype code");
check(tplinkTypeCode('KasaKLAP Light') == 'kasaklaplight' && tplinkTypeCode('TPLink Light') == 'light', "light codes");
check(tplinkTypeCode(tplinkSuggestType('tdp', 'AES', 'SMART.TAPOPLUG')) == '', "unsupported has no code");

echo "the sweep reaches a device that broadcasts miss\n";
// No broadcast targets at all: only the unicast sweep can find it.
$swept = tplinkDiscover(1.0, array(), array('legacy' => array($legacyPort), 'tdp' => array()), array('127.0.0.2', '127.0.0.1'));
check(isset($swept['127.0.0.1']) && $swept['127.0.0.1']['name'] == 'Porch Strip', "swept device found");

echo "suggested plugin types\n";
check(tplinkSuggestType('tdp', 'KLAP', 'SMART.TAPOBULB') == 'KasaKLAP Light', "bulb");
check(strpos(tplinkSuggestType('tdp', 'AES', 'SMART.TAPOPLUG'), 'old firmware') !== false, "AES firmware");
check(tplinkSuggestType('tdp', 'KLAP', 'IOT.SMARTPLUGSWITCH') == 'TPLink Switch/Plug', "Kasa plug on KLAP");
check(tplinkSuggestType('tdp', 'KLAP', 'IOT.SMARTBULB') == 'TPLink Light', "Kasa bulb on KLAP");
check(tplinkSuggestType('legacy', '', 'IOT.SMARTBULB') == 'TPLink Light', "legacy bulb");
check(count(tplinkBroadcastTargets()) >= 1, "broadcast targets");

echo "address ranges\n";
$r = tplinkParseRanges('192.168.1.0/30');
check($r['hosts'] == array('192.168.1.1', '192.168.1.2') && $r['error'] == '', "CIDR leaves out network and broadcast");
$r = tplinkParseRanges('10.0.0.20-23, 10.0.0.22 10.0.0.50-10.0.0.51');
check($r['hosts'] == array('10.0.0.20', '10.0.0.21', '10.0.0.22', '10.0.0.23', '10.0.0.50', '10.0.0.51'), "short and long ranges, deduplicated");
$r = tplinkParseRanges('10.0.0.0/8');
check(count($r['hosts']) == 0 && strpos($r['error'], 'too many') !== false, "huge range refused");
$r = tplinkParseRanges('kitchen');
check(count($r['hosts']) == 0 && $r['error'] != '', "junk reported");
check(count(tplinkParseRanges('192.168.1.0/24')['hosts']) == 254, "a /24 is 254 hosts");
foreach (tplinkLocalSweepHosts() as $h) {
    check(ip2long($h) !== false, "local sweep host $h is an address");
}

echo "MAC addresses\n";
check(tplinkNormalizeMac('aa-bb-cc-00-00-01') == 'AABBCC000001', "dashes");
check(tplinkNormalizeMac('AA:BB:CC:00:00:01') == 'AABBCC000001', "colons");
check(tplinkNormalizeMac('aabbcc00000') == '', "short is not a MAC");
check(tplinkFormatMac('aabbcc000001') == 'AA:BB:CC:00:00:01', "format");

echo "matching discovery with the config\n";
$found = array(
    '10.0.0.5' => array('ip' => '10.0.0.5', 'name' => 'Strip', 'mac' => 'AA:BB:CC:00:00:01', 'code' => 'switch',
                        'outlets' => 2, 'outletNames' => array('Tree', '')),
    '10.0.0.9' => array('ip' => '10.0.0.9', 'name' => 'Bulb', 'mac' => 'AA:BB:CC:00:00:09', 'code' => 'kasaklaplight',
                        'outlets' => 0, 'outletNames' => array()),
    '10.0.0.7' => array('ip' => '10.0.0.7', 'name' => 'Plug', 'mac' => 'AA:BB:CC:00:00:07', 'code' => 'switch',
                        'outlets' => 0, 'outletNames' => array()),
);
$config = array(
    array('ip' => '10.0.0.5', 'plugnumber' => 1, 'devicetype' => 'switch'),               // no MAC yet
    array('ip' => '10.0.0.30', 'plugnumber' => 0, 'devicetype' => 'kasaklaplight', 'mac' => 'aa-bb-cc-00-00-09'), // moved
    array('ip' => '10.0.0.44', 'plugnumber' => 0, 'devicetype' => 'switch', 'mac' => 'AA:BB:CC:00:00:44'),       // gone
    array('ip' => '10.0.0.45', 'plugnumber' => 0, 'devicetype' => 'switch'),               // gone, no MAC
);
tplinkMatchConfig($found, $config);
check(count($found['10.0.0.5']['entries']) == 1 && $found['10.0.0.5']['entries'][0]['plugnumber'] == 2, "only the missing outlet is offered");
check($found['10.0.0.5']['entries'][0]['name'] == 'Strip' && $found['10.0.0.5']['entries'][0]['mac'] == 'AA:BB:CC:00:00:01', "outlet entry carries name and MAC");
check($found['10.0.0.5']['learn'] == array(array('ip' => '10.0.0.5', 'plugnumber' => 1)), "entry without MAC learns it");
check($found['10.0.0.9']['moved'] == array(array('ip' => '10.0.0.30', 'plugnumber' => 0)), "moved device spotted by MAC");
check(count($found['10.0.0.9']['entries']) == 0, "moved device isn't offered as new");
check(count($found['10.0.0.7']['entries']) == 1 && $found['10.0.0.7']['entries'][0]['plugnumber'] == 0, "new plug offered");
$missing = tplinkMissingEntries($found, $config);
check(count($missing) == 2 && $missing[0]['ip'] == '10.0.0.44' && $missing[1]['ip'] == '10.0.0.45', "unanswered entries listed");

if (isset($argv[3])) {
    $httpPort = (int)$argv[3];
    $base = "http://127.0.0.1:$httpPort";
    $post = function ($path, $body) use ($base) {
        file_get_contents($base . $path, false, stream_context_create(array('http' => array(
            'method' => 'POST', 'header' => "Content-Type: application/json\r\n", 'content' => $body))));
    };
    $saved = array(
        'TapoAuthV1' => base64_encode(md5(md5('user@example.com', true) . md5("s3cret!$ \"quoted\"", true), true)),
        'TapoAuthV2' => base64_encode(hash('sha256', sha1('user@example.com', true) . sha1("s3cret!$ \"quoted\"", true), true)),
    );

    echo "KLAP name lookup (Tapo, v2)\n";
    $post('/test/reset', '{}');
    $found = array('127.0.0.1' => array('ip' => '127.0.0.1', 'name' => '', 'type' => 'SMART.TAPOPLUG', 'protocol' => 'KLAP',
                                       'httpPort' => $httpPort, 'outlets' => 0, 'outletNames' => array()));
    tplinkLookupNames($found, $saved);
    $d = $found['127.0.0.1'];
    check($d['name'] === "Porch Strip \u{2728}", "nickname decoded: " . $d['name']);
    check($d['outlets'] == 3 && $d['outletNames'] == array('Outlet 1', 'Outlet 2', 'Outlet 3'), "strip outlets in position order");
    check(!isset($d['note']), "no note with the saved account");

    echo "KLAP name lookup with chunked replies\n";
    $post('/test/set', '{"chunked": true}');
    $found['127.0.0.1']['name'] = '';
    tplinkLookupNames($found, $saved);
    check($found['127.0.0.1']['name'] === "Porch Strip \u{2728}", "chunked reply decoded");

    echo "KLAP name lookup (Kasa on KLAP, v1)\n";
    $post('/test/reset', '{}');
    $post('/test/set', '{"version": 1}');
    $found = array('127.0.0.1' => array('ip' => '127.0.0.1', 'name' => '', 'type' => 'IOT.SMARTPLUGSWITCH', 'protocol' => 'KLAP',
                                       'httpPort' => $httpPort, 'outlets' => 0, 'outletNames' => array()));
    tplinkLookupNames($found, $saved);
    check($found['127.0.0.1']['name'] == 'Kasa on KLAP', "IOT alias over KLAP");

    echo "KLAP name lookup with the factory account\n";
    $post('/test/reset', '{}');
    $post('/test/set', '{"username": "test@tp-link.net", "password": "test"}');
    $found['127.0.0.1']['type'] = 'SMART.TAPOPLUG';
    $found['127.0.0.1']['name'] = '';
    tplinkLookupNames($found, $saved);
    check($found['127.0.0.1']['name'] === "Porch Strip \u{2728}" && $found['127.0.0.1']['note'] == 'Still on the factory account', "default account noted");

    echo "KLAP name lookup with a wrong account\n";
    $post('/test/reset', '{}');
    $post('/test/set', '{"username": "someone@else.com"}');
    $found['127.0.0.1']['name'] = '';
    unset($found['127.0.0.1']['note']);
    tplinkLookupNames($found, $saved);
    check($found['127.0.0.1']['name'] === '' && strpos($found['127.0.0.1']['note'], 'did not accept') !== false, "wrong account explained");

    echo "KLAP name lookup of a device that isn't there\n";
    $found = array('127.0.0.1' => array('ip' => '127.0.0.1', 'name' => '', 'type' => 'SMART.TAPOPLUG', 'protocol' => 'KLAP',
                                       'httpPort' => 1, 'outlets' => 0, 'outletNames' => array()));
    $t = microtime(true);
    tplinkLookupNames($found, $saved, 1.0);
    check(microtime(true) - $t < 3 && strpos($found['127.0.0.1']['note'], 'no answer') !== false, "dead device times out quickly");
}

echo $failures === 0 ? "discovery checks passed\n" : "$failures discovery failures\n";
exit($failures === 0 ? 0 : 1);
