#pragma once

#include "TPLinkItem.h"
#include "BaseLight.h"

// Any TP-Link bulb, Kasa or Tapo; see TPLinkItem for how it finds out which
// commands the bulb takes. Kasa bulbs fade over `period` ms; Tapo bulbs have
// no fade time and ignore it.
class TPLinkLight : public TPLinkItem, public BaseLight{
public:
    // The ports are fixed on real devices; only the tests change them.
    TPLinkLight(std::string const& ip, unsigned int startChannel,
                tplink::tapo::Credentials const& klapCredentials = tplink::tapo::Credentials(),
                uint16_t legacyPort = 9999, uint16_t klapPort = 80);
    virtual ~TPLinkLight();

    std::string GetType() const override { return "TPLinkLight"; }

    bool setLightOnRGB( uint8_t r, uint8_t g, uint8_t b, int color_Temp = 0, int period = 0) override;
    bool setLightOnHSV( int hue, int saturation, int brightness, int color_Temp = 0, int period = 0) override;
    bool setLightOff() override;

private:
    bool sendIot(std::string const& cmd);
    bool sendSmart(std::string const& paramsJson);
};
