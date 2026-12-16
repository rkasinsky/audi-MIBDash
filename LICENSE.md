# Licensing by component

This repository contains separately licensed components.

| Component | Terms |
| --- | --- |
| Original ESP32-C3 firmware, build tools and tests under [firmware/](firmware/) | [PolyForm Noncommercial 1.0.0](firmware/LICENSE.md) with the [required project notice](firmware/NOTICE) |
| [MIBDash Java patch](patches/crec-allroad.patch) | [GNU GPL version 3](patches/LICENSE), with the existing upstream disclaimer |

## ESP32-C3

You can use, modify and share the original firmware for purposes permitted by the PolyForm Noncommercial license. When you share any part of it, provide the license text or its URL and retain this line from [firmware/NOTICE](firmware/NOTICE).

```text
Required Notice: Audi MIBDash CREC — ESP32-C3 telemetry bridge by the Audi MIBDash contributors.
```

This notice belongs with the distributed material. You do not need to add a logo to the vehicle display.

For uses outside the permitted purposes, including commercial use of this firmware, obtain a separate written license from the relevant rights holders first. Attribution alone does not grant that permission. The parties may negotiate a fee or a revenue share. No automatic payment or percentage is established here.

For inquiries, open an issue titled **Firmware licensing inquiry** with a short, non-confidential description of the intended use. An issue is not a grant of rights.

## MIBDash

The [upstream application](https://github.com/L0r3kp/MIBDash) and its GPL-covered patch are independent of the firmware license above. The noncommercial condition and the firmware notice do not apply to the GPL-covered code. GPLv3 permits commercial distribution subject to its terms.

## Other material

No project-wide license is granted for material outside the scopes above. Third-party code, libraries, fonts, assets and trademarks retain their own terms. This document does not change prior grants or grant rights to Audi firmware.
