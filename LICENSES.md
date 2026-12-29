# Licences

| Component | Version | Licence | Used for |
|---|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) | 9.0.7 | AGPLv3 **or** commercial JUCE licence | Application framework, audio devices, file formats |
| ASIO SDK headers (bundled with JUCE) | 2.3 | GPLv3 **or** Steinberg ASIO licence | ASIO on Windows |

JUCE bundles further third-party code, listed in its `JUCE.spdx.json`.

## What this means for distribution

With no commercial licences in place, these components are used under AGPLv3 and GPLv3. Anyone given a build must then be offered the complete source code of StudioForge Pro under AGPLv3.

To distribute it as closed-source software you need both:

1. a commercial JUCE licence, and
2. a signed Steinberg ASIO licence, or builds made with `-DSF_ENABLE_ASIO=OFF`.

This is a summary, not legal advice. The owner of this repository still needs to choose which route applies and add a `LICENSE` file for StudioForge Pro's own code.

ASIO is a trademark of Steinberg Media Technologies GmbH.
