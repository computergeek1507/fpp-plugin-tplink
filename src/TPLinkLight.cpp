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

TPLinkLight::TPLinkLight(std::string const& ip, unsigned int startChannel,
                         tplink::tapo::Credentials const& klapCredentials):
 BaseItem(ip,startChannel), TPLinkItem(ip,startChannel,klapCredentials), BaseLight(ip,startChannel)

{
}

TPLinkLight::~TPLinkLight() {

}

bool TPLinkLight::setLightOnHSV( int hue, int saturation, int brightness, int color_Temp, int period) {
    //{"smartlife.iot.smartbulb.lightingservice":{"transition_light_state":{"ignore_default":1,"transition_period":150,"mode":"normal","hue":120,"on_off":1,"saturation":65,"color_temp":0,"brightness":10}}}

    // Kasa bulbs take hue 0-360, saturation 0-100 and brightness 1-100.
    // Brightness 0 (a black channel) turns the bulb off instead of being ignored.
    if (brightness <= 0) {
        return setLightOff();
    }
    hue = ((hue % 360) + 360) % 360;
    saturation = std::max(0, std::min(100, saturation));
    brightness = std::max(1, std::min(100, brightness));

    const std::string cmd = "{\"smartlife.iot.smartbulb.lightingservice\":{\"transition_light_state\":{\"ignore_default\":1,\"transition_period\":" + std::to_string(period) + ",\"mode\":\"normal\",\"hue\":" 
    + std::to_string(hue) + ",\"on_off\":1,\"saturation\":" + std::to_string(saturation) + ",\"color_temp\":" + std::to_string(color_Temp) + ",\"brightness\":" + std::to_string(brightness) + "}}}";
    return !sendCmd(cmd).empty();
}

bool TPLinkLight::setLightOff(){

    const std::string cmd = "{\"smartlife.iot.smartbulb.lightingservice\":{\"transition_light_state\":{\"ignore_default\":1,\"transition_period\":0,\"mode\":\"normal\",\"on_off\":0}}}";
    return !sendCmd(cmd).empty();
}

bool TPLinkLight::setLightOnRGB( uint8_t r, uint8_t g, uint8_t b, int color_Temp, int period) {
    int hue, saturation, brightness;
    RGBToHueSatBright(r, g, b, hue, saturation, brightness);
    return setLightOnHSV(hue, saturation, brightness, color_Temp, period);
}
