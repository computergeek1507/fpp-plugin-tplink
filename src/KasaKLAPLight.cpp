#include "KasaKLAPLight.h"

#include <algorithm>
#include <string>

KasaKLAPLight::KasaKLAPLight(std::string const& ip, unsigned int startChannel,
                     tplink::tapo::Credentials const& credentials) :
    BaseItem(ip, startChannel), KasaKLAPItem(ip, startChannel, credentials),
    BaseLight(ip, startChannel)
{
}

KasaKLAPLight::~KasaKLAPLight() {
}

// A Kasa bulb on the old IOT commands needs the TPLink Light type, which
// speaks those (over KLAP too, when port 9999 is closed).
bool KasaKLAPLight::iotBulb() {
    if (!usesIot()) {
        return false;
    }
    if (!m_warnedIot.exchange(true)) {
        LogWarn(VB_PLUGIN, "KasaKLAP %s is a Kasa bulb on the older commands; set its Device Type to TPLink Light\n",
                m_ipAddress.c_str());
    }
    return true;
}

// Tapo bulbs take hue 0-360, saturation 0-100 and brightness 1-100; a colour
// temperature, when given (in kelvin), takes precedence over hue and saturation.
// Brightness 0 turns the bulb off. Tapo has no fade time, so `period` is unused.
bool KasaKLAPLight::setLightOnHSV(int hue, int saturation, int brightness, int color_Temp, int period) {
    if (iotBulb()) {
        return false;
    }
    if (brightness <= 0) {
        return setLightOff();
    }
    hue = ((hue % 360) + 360) % 360;
    saturation = std::max(0, std::min(100, saturation));
    brightness = std::max(1, std::min(100, brightness));

    std::string params = "{\"device_on\":true,\"brightness\":" + std::to_string(brightness);
    if (color_Temp > 0) {
        params += ",\"color_temp\":" + std::to_string(color_Temp);
    } else {
        params += ",\"hue\":" + std::to_string(hue) + ",\"saturation\":" + std::to_string(saturation) +
                  ",\"color_temp\":0";
    }
    params += "}";
    tplink::json::Value result;
    return call("set_device_info", params, result);
}

bool KasaKLAPLight::setLightOff() {
    if (iotBulb()) {
        return false;
    }
    tplink::json::Value result;
    return call("set_device_info", "{\"device_on\":false}", result);
}

bool KasaKLAPLight::setLightOnRGB(uint8_t r, uint8_t g, uint8_t b, int color_Temp, int period) {
    int hue, saturation, brightness;
    RGBToHueSatBright(r, g, b, hue, saturation, brightness);
    return setLightOnHSV(hue, saturation, brightness, color_Temp, period);
}
