<?php
// Runs discovery and returns the results table as an HTML fragment, which the
// About page loads into itself (plugin.php?plugin=fpp-plugin-tplink&page=discover_results.php&nopage=1).
//   sweep=1        also probe every address of this box's own networks
//   range=...      also probe these addresses (192.168.20.0/24, 10.0.0.20-80, ...)
//   names=0        skip logging in to KLAP devices for their names
require_once "common.php";
require_once __DIR__ . "/discover_common.php";

header("Content-Type: text/html; charset=utf-8");
header("Cache-Control: no-store");

function tplinkH($v) {
    return htmlspecialchars((string)$v, ENT_QUOTES, 'UTF-8');
}

// FPP writes the plugin's settings as `Name = "value"` lines.
function tplinkReadPluginSettings($file) {
    $out = array();
    if (!is_readable($file)) {
        return $out;
    }
    foreach (file($file, FILE_IGNORE_NEW_LINES) as $line) {
        $eq = strpos($line, '=');
        if ($eq === false) {
            continue;
        }
        $k = trim(substr($line, 0, $eq));
        $v = trim(substr($line, $eq + 1));
        if (strlen($v) >= 2 && $v[0] == '"' && substr($v, -1) == '"') {
            $v = substr($v, 1, -1);
        }
        $out[$k] = $v;
    }
    return $out;
}

if (!function_exists('socket_create')) {
    echo "<p>Discovery needs PHP's sockets extension, which is missing on this system.</p>\n";
    return;
}

set_time_limit(120);
$sweepHosts = array();
$notes = array();
if (!empty($_GET['sweep'])) {
    $sweepHosts = tplinkLocalSweepHosts();
}
if (isset($_GET['range']) && trim($_GET['range']) !== '') {
    $r = tplinkParseRanges($_GET['range']);
    if ($r['error'] !== '') {
        $notes[] = $r['error'];
    }
    $sweepHosts = array_values(array_unique(array_merge($sweepHosts, $r['hosts'])));
}

$found = tplinkDiscover(count($sweepHosts) > 0 ? 4.0 : 3.0, null, null, $sweepHosts);
if (isset($found['error'])) {
    echo "<p>" . tplinkH($found['error']) . "</p>\n";
    return;
}
if (!isset($_GET['names']) || $_GET['names'] !== '0') {
    tplinkLookupNames($found, tplinkReadPluginSettings($settings['configDirectory'] . "/plugin.fpp-plugin-tplink"));
}

$cfgFile = $settings['configDirectory'] . "/plugin.tplink.json";
$cfg = file_exists($cfgFile) ? json_decode(file_get_contents($cfgFile), true) : array();
if (!is_array($cfg)) {
    $cfg = array();
}
tplinkMatchConfig($found, $cfg);
$missing = tplinkMissingEntries($found, $cfg);

foreach ($notes as $n) {
    echo "<p class='warning'>" . tplinkH($n) . "</p>\n";
}
$scanned = count($sweepHosts) > 0 ? " (broadcast, plus " . count($sweepHosts) . " address" . (count($sweepHosts) == 1 ? "" : "es") . " one by one)" : " (broadcast)";
if (count($found) == 0) {
    echo "<p>No devices answered" . tplinkH($scanned) . ". If yours are on another subnet or VLAN, or your Wi-Fi drops broadcasts, " .
         "tick <b>Scan addresses one by one</b> or enter their range and run discovery again.</p>\n";
} else {
    echo "<p>Found " . count($found) . " device" . (count($found) == 1 ? '' : 's') . tplinkH($scanned) . ".</p>\n";
    $learnAll = array();
    echo "<table class='fppSelectableRowTable' style='width:100%'><thead><tr class='fppTableHeader'>";
    foreach (array('IP', 'Name', 'Model', 'Device Type', 'Outlets', 'Protocol', 'MAC', 'Use Plugin Type', '') as $h) {
        echo "<th>" . $h . "</th>";
    }
    echo "</tr></thead><tbody>\n";
    foreach ($found as $d) {
        echo "<tr>";
        foreach (array('ip', 'name', 'model', 'type', 'outlets', 'protocol', 'mac', 'suggest') as $k) {
            $v = ($k == 'outlets' && !$d[$k]) ? '' : $d[$k];
            if ($k == 'name' && $v === '' && isset($d['note'])) {
                echo "<td><i>" . tplinkH($d['note']) . "</i></td>";
                continue;
            }
            echo "<td>" . tplinkH($v);
            if ($k == 'name' && isset($d['note']) && $v !== '') {
                echo "<br><small>" . tplinkH($d['note']) . "</small>";
            }
            echo "</td>";
        }
        echo "<td>";
        if (count($d['moved']) > 0) {
            // Same device (by MAC), new address: DHCP gave it another IP.
            $from = array_values(array_unique(array_map(function ($m) { return $m['ip']; }, $d['moved'])));
            echo "Moved from " . tplinkH(implode(', ', $from)) . "<br>";
            echo "<input type='button' class='buttons genericButton' value='Update IP' data-mac='" . tplinkH(tplinkFormatMac($d['mac'])) .
                 "' data-ip='" . tplinkH($d['ip']) . "' onclick='TPLinkUpdateMovedDevice(this);' />";
        } elseif (count($d['entries']) > 0) {
            $label = count($d['entries']) > 1 ? "Add " . count($d['entries']) . " outlets" : "Add";
            echo "<input type='button' class='buttons genericButton' value='" . $label . "' data-entries='" .
                 tplinkH(json_encode($d['entries'])) . "' onclick='AddDiscoveredDevice(this);' />";
        } elseif ($d['configured']) {
            echo "Added";
        }
        foreach ($d['learn'] as $l) {
            $learnAll[] = array('ip' => $l['ip'], 'plugnumber' => $l['plugnumber'], 'mac' => tplinkFormatMac($d['mac']));
        }
        echo "</td></tr>\n";
    }
    echo "</tbody></table>\n";
    if (count($learnAll) > 0) {
        echo "<p>" . count($learnAll) . " configured entr" . (count($learnAll) == 1 ? 'y doesn\'t' : 'ies don\'t') .
             " know " . (count($learnAll) == 1 ? 'its' : 'their') . " device's MAC address yet. Saving it lets discovery spot the device when your router gives it a new IP. " .
             "<input type='button' class='buttons genericButton' value='Remember MAC addresses' data-learn='" .
             tplinkH(json_encode($learnAll)) . "' onclick='TPLinkLearnMacs(this);' /></p>\n";
    }
    echo "<p>Added devices get start channel 0 (commands only); set a start channel on the Config page to drive a plug from a sequence.</p>\n";
}
if (count($missing) > 0) {
    echo "<p><b>Not found:</b> ";
    $list = array();
    foreach ($missing as $e) {
        $label = $e['ip'] . ((isset($e['plugnumber']) && intval($e['plugnumber']) > 0) ? " plug " . intval($e['plugnumber']) : '');
        if (isset($e['name']) && $e['name'] !== '') {
            $label .= " (" . $e['name'] . ")";
        }
        $list[] = tplinkH($label);
    }
    echo implode(', ', array_unique($list)) . ". These configured devices didn't answer; they may be off, " .
         "on another network (try the address scan), or have a new IP that discovery can only match once their MAC is remembered.</p>\n";
}
