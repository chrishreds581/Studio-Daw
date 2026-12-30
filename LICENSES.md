# Licences

| Component | Version | Licence | Used for |
|---|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) | 9.0.7 | AGPLv3 **or** commercial JUCE licence | Application framework, audio devices, file formats |
| ASIO SDK headers (bundled with JUCE) | 2.3 | GPLv3 **or** Steinberg ASIO licence | ASIO on Windows |
| VST3 SDK (bundled with JUCE) | 3.8 | MIT | Loading VST3 plugins |
| [LAME](https://lame.sourceforge.io) | 3.99.5 | LGPL 2 or later | MP3 export |
| [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) and [Linear](https://github.com/Signalsmith-Audio/linear) | 1.4.0 and 0.6.4 | MIT | Changing the speed of recordings |
| [NeuralAmpModelerCore](https://github.com/sdatkinson/NeuralAmpModelerCore) | 0.7.0 | MIT, copyright 2023 Steven Atkinson | Playing captured amps |
| [Eigen](https://eigen.tuxfamily.org) | 5.0 | MPL 2.0 | Fast matrix sums for captured amps |
| [JSON for Modern C++](https://github.com/nlohmann/json) | 3.12.0 | MIT, copyright Niels Lohmann | Reading `.nam` files |

JUCE bundles further third-party code, listed in its `JUCE.spdx.json`.

## What this means for distribution

With no commercial licences in place, these components are used under AGPLv3 and GPLv3. Anyone given a build of 581 or 581 Amps must then be offered its complete source code under AGPLv3.

To distribute it as closed-source software you need both:

1. a commercial JUCE licence, and
2. a signed Steinberg ASIO licence, or builds made with `-DSF_ENABLE_ASIO=OFF`.

LAME is linked into the app. If you distribute 581 closed-source, the LGPL also requires you to let people relink it with their own version of LAME, or to leave MP3 export out.

This is a summary, not legal advice. The owner of this repository still needs to choose which route applies and add a `LICENSE` file for 581's own code.

VST is a registered trademark, and ASIO a trademark, of Steinberg Media Technologies GmbH.
