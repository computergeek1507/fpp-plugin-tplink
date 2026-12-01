#include "TPLinkLight.h"

#include <stdlib.h>
#include <cstdint>
#include <thread>
#include <cmath>
#include <algorithm>

#include <arpa/inet.h>  // for inet_pton
#include <netinet/in.h> // for sockaddr_in, htons
#include <stdint.h>     // for uint16_t, uint8_t, uint32_t
#include <stdio.h>      // for printf
#include <sys/socket.h> // for AF_INET, connect, send, socket, SOCK_STREAM
#include <unistd.h>     // for close, read
#include <string>       // for string
#include <cstring>      // for ??? memcpy, memset, strncpy


#include <iostream>
#include <istream>
#include <ostream>

#include "core/KasaProtocol.h"

TPLinkLight::TPLinkLight(std::string const& ip, unsigned int startChannel,
                         tplink::tapo::Credentials const& klapCredentials,
                         uint16_t legacyPort, uint16_t klapPort):
 BaseItem(ip,startChannel), TPLinkItem(ip,startChannel,klapCredentials,legacyPort,klapPort), BaseLight(ip,startChannel)
{
}

TPLinkLight::~TPLinkLight() {

}

bool TPLinkLight::sendIot(std::string const& cmd) {
    const std::string reply = sendCmd(cmd);
    if (reply.empty()) {
        return false;
    }
    if (const long long code = tplink::kasa::replyErrCode(reply)) {
        LogWarn(VB_PLUGIN, "TPLink %s refused the command (err_code %lld): %s\n", m_ipAddress.c_str(), code,
                reply.substr(0, 200).c_str());
        return false;
    }
    return true;
}

bool TPLinkLight::sendSmart(std::string const& paramsJson) {
    tplink::json::Value result;
    return smartCall("set_device_info", paramsJson, result, nullptr);
}

// Hue 0-360, saturation 0-100 and brightness 1-100 for both kinds of bulb; a
// colour temperature, when given (in kelvin), takes precedence over hue and
// saturation. Brightness 0 (a black channel) turns the bulb off instead of
// being ignored.
bool TPLinkLight::setLightOnHSV( int hue, int saturation, int brightness, int color_Temp, int period) {
    if (brightness <= 0) {
        return setLightOff();
    }
    hue = ((hue % 360) + 360) % 360;
    saturation = std::max(0, std::min(100, saturation));
    brightness = std::max(1, std::min(100, brightness));

    switch (dialect(nullptr)) {
    case Dialect::Iot: {
        //{"smartlife.iot.smartbulb.lightingservice":{"transition_light_state":{"ignore_default":1,"transition_period":150,"mode":"normal","hue":120,"on_off":1,"saturation":65,"color_temp":0,"brightness":10}}}
        const std::string cmd = "{\"smartlife.iot.smartbulb.lightingservice\":{\"transition_light_state\":{\"ignore_default\":1,\"transition_period\":" + std::to_string(period) + ",\"mode\":\"normal\",\"hue\":"
        + std::to_string(hue) + ",\"on_off\":1,\"saturation\":" + std::to_string(saturation) + ",\"color_temp\":" + std::to_string(color_Temp) + ",\"brightness\":" + std::to_string(brightness) + "}}}";
        return sendIot(cmd);
    }
    case Dialect::Smart: {
        std::string params = "{\"device_on\":true,\"brightness\":" + std::to_string(brightness);
        if (color_Temp > 0) {
            params += ",\"color_temp\":" + std::to_string(color_Temp);
        } else {
            params += ",\"hue\":" + std::to_string(hue) + ",\"saturation\":" + std::to_string(saturation) +
                      ",\"color_temp\":0";
        }
        params += "}";
        return sendSmart(params);
    }
    case Dialect::Unknown:
        break;
    }
    return false;
}

bool TPLinkLight::setLightOff(){
    switch (dialect(nullptr)) {
    case Dialect::Iot:
        return sendIot("{\"smartlife.iot.smartbulb.lightingservice\":{\"transition_light_state\":{\"ignore_default\":1,\"transition_period\":0,\"mode\":\"normal\",\"on_off\":0}}}");
    case Dialect::Smart:
        return sendSmart("{\"device_on\":false}");
    case Dialect::Unknown:
        break;
    }
    return false;
}

bool TPLinkLight::setLightOnRGB( uint8_t r, uint8_t g, uint8_t b, int color_Temp, int period) {
    int hue, saturation, brightness;
    RGBToHueSatBright(r, g, b, hue, saturation, brightness);
    return setLightOnHSV(hue, saturation, brightness, color_Temp, period);
}
