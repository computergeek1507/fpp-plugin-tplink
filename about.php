  <div style="margin:0 auto;"> <br />
    <fieldset style="padding: 10px; border: 2px solid #000;">
      <legend>TPLink Plugin Info</legend>
      <div style="overflow: hidden; padding: 10px;">
    <div>
      <div id='credits'>
        <b>TPLink Plugin Developed By:</b><br />
		<br />
        Scott Hanson (computergeek1507)<br />
		<br />
        <a href='https://github.com/computergeek1507/fpp-plugin-tplink'>Git Repository</a><br>
        <a href='https://github.com/computergeek1507/fpp-plugin-tplink/issues'>Bug Reporter</a><br>
		<br />
      </div>
    </div>
    </fieldset>
    <br />
    <fieldset style="padding: 10px; border: 2px solid #000;">
      <legend>TPLink Plugin Discovery</legend>
      <div style="overflow: hidden; padding: 10px;">
        <p>Discovery asks the network for Kasa and Tapo devices, then logs in to Tapo/KLAP devices (with the Kasa/Tapo Account from the Config page) to read their names and outlets.</p>
        <p>
          <label><input type='checkbox' id='tplinkSweep' /> Scan addresses one by one</label>
          &nbsp; Also scan: <input type='text' id='tplinkRange' size='36' placeholder='e.g. 192.168.20.0/24, 10.0.0.20-80' />
        </p>
        <p><small>Tick the scan when devices are missing: mesh Wi-Fi and some access points drop broadcasts, and a router never passes them to another subnet or VLAN. It probes each address of this FPP's own networks (and any range you enter) and takes a few seconds longer.</small></p>
        <input type='button' id='tplinkDiscoverButton' class='buttons genericButton' value='Run Discovery' onclick='TPLinkRunDiscovery();' />
        <span id='tplinkDiscoverStatus'></span>
        <div id='tplinkDiscoverResults' style='margin-top: 10px;'></div>
<script>
(function () {
    try {
        $('#tplinkSweep').prop('checked', localStorage.getItem('tplinkSweep') == '1');
        $('#tplinkRange').val(localStorage.getItem('tplinkRange') || '');
    } catch (e) {}
})();

function TPLinkRunDiscovery() {
    var sweep = $('#tplinkSweep').is(':checked');
    var range = $('#tplinkRange').val().trim();
    try {
        localStorage.setItem('tplinkSweep', sweep ? '1' : '0');
        localStorage.setItem('tplinkRange', range);
    } catch (e) {}
    $('#tplinkDiscoverButton').prop('disabled', true);
    $('#tplinkDiscoverStatus').text(sweep || range != '' ? 'Searching and scanning addresses...' : 'Searching...');
    $.ajax({
        url: 'plugin.php?plugin=fpp-plugin-tplink&page=discover_results.php&nopage=1',
        data: { sweep: sweep ? 1 : 0, range: range },
        cache: false,
        timeout: 120000
    }).done(function (html) {
        $('#tplinkDiscoverResults').html(html);
        $('#tplinkDiscoverStatus').text('');
    }).fail(function (xhr, status) {
        $('#tplinkDiscoverStatus').text('Discovery failed (' + (xhr.status || status) + ').');
    }).always(function () {
        $('#tplinkDiscoverButton').prop('disabled', false);
    });
}

// Reads plugin.tplink.json fresh (so entries added meanwhile on the Config
// page are kept), lets `change` edit it, and saves it as the Config page's
// Save does. `done(ok)` is called afterwards.
var TPLinkEditQueue = $.Deferred().resolve().promise();
function TPLinkEditConfig(change, done) {
    // Edits run one after another, each on what the previous one saved, so
    // two quick clicks can't both read the old file and undo each other.
    TPLinkEditQueue = TPLinkEditQueue.then(function () {
        var finished = $.Deferred();
        var end = function (ok) { done(ok); finished.resolve(); };
        var save = function (config) {
            if (!Array.isArray(config)) {
                config = [];
            }
            change(config);
            $.ajax({
                type: 'POST',
                url: 'api/configfile/plugin.tplink.json',
                data: JSON.stringify(config),
                processData: false,
                contentType: 'application/json',
                success: function () { SetRestartFlag(2); end(true); },
                error: function () { end(false); }
            });
        };
        $.ajax({ url: 'api/configfile/plugin.tplink.json', dataType: 'json', cache: false })
            .done(save)
            .fail(function (xhr) {
                if (xhr.status == 404) {
                    save([]);
                } else {
                    end(false);
                }
            });
        return finished.promise();
    });
}

function TPLinkMac(mac) {
    var hex = String(mac || '').replace(/[^0-9a-f]/gi, '').toUpperCase();
    return hex.length == 12 ? hex : '';
}

function TPLinkSameEntry(c, e) {
    return c.ip == e.ip && parseInt(c.plugnumber || 0, 10) == parseInt(e.plugnumber || 0, 10);
}

function TPLinkButtonDone(button, doneText) {
    return function (ok) {
        if (ok) {
            $(button).replaceWith(doneText);
        } else {
            $(button).prop('disabled', false).val('Failed - retry');
        }
    };
}

function AddDiscoveredDevice(button) {
    var entries = JSON.parse($(button).attr('data-entries'));
    $(button).prop('disabled', true).val('Adding...');
    TPLinkEditConfig(function (config) {
        entries.forEach(function (e) {
            if (!config.some(function (c) { return TPLinkSameEntry(c, e); })) {
                config.push(e);
            }
        });
    }, TPLinkButtonDone(button, 'Added'));
}

// DHCP gave a known device (matched by MAC) a new address: point every entry
// for it at the new one.
function TPLinkUpdateMovedDevice(button) {
    var mac = TPLinkMac($(button).attr('data-mac'));
    var ip = $(button).attr('data-ip');
    $(button).prop('disabled', true).val('Updating...');
    TPLinkEditConfig(function (config) {
        config.forEach(function (c) {
            if (mac != '' && TPLinkMac(c.mac) == mac) {
                c.ip = ip;
            }
        });
    }, TPLinkButtonDone(button, 'Updated to ' + ip));
}

function TPLinkLearnMacs(button) {
    var learn = JSON.parse($(button).attr('data-learn'));
    $(button).prop('disabled', true).val('Saving...');
    TPLinkEditConfig(function (config) {
        learn.forEach(function (l) {
            config.forEach(function (c) {
                if (TPLinkSameEntry(c, l) && TPLinkMac(c.mac) == '') {
                    c.mac = l.mac;
                }
            });
        });
    }, TPLinkButtonDone(button, 'Saved'));
}
</script>
      </div>
    </fieldset>
  </div>
