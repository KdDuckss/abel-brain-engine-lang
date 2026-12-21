# ABEL — physical-model speech synthesis

ABEL is a small C++17 text-to-speech experiment. It converts a limited set of
English spelling patterns into phonemes, generates differentiated
Rosenberg-style glottal-flow pulses, and filters them through persistent
vocal-tract formant resonators. Plosives have closure and release phases;
fricatives use a separate turbulent-noise source. It writes mono 16-bit PCM
WAV audio.

The air model estimates density and speed of sound from temperature and
pressure (including humidity), oxygen partial pressure, and breath velocity
from a simplified subglottal pressure model. Ambient wind pressure affects the
airflow estimate, and fricative noise approximates turbulent airflow. Gravity
contributes a hydrostatic pressure correction along the airway; for a
human-sized tract this effect is tiny.

This is a physics-inspired synthesis demo, **not** a detailed anatomical
simulation or a natural-sounding production TTS system. A small built-in
English pronunciation dictionary handles common words, with spelling-based
fallback rules for other words; pronunciation and intelligibility remain
limited.

## Build and use

```sh
cmake -S . -B build
cmake --build build
./build/abel --say "Hello, world!" --output hello.wav
```

Run tests with:

```sh
ctest --test-dir build --output-on-failure
```

Open the GitHub Pages site to listen to 67 generated examples or enter your
own text in the browser-side C++/WebAssembly synthesizer. Select either the
lower-pitched ABEL preset or Abigail, which uses a higher pitch and shorter
tract setting for a brighter, more feminine voice. These are stylized presets,
not realistic biological voice models. The site requires an HTTP server
because browsers restrict WebAssembly loading from `file://` pages.

Rebuild the local example WAVs after changing the synthesizer with:

```sh
bash scripts/generate_examples.sh
```

The Pages workflow builds the native WAV generator and the WebAssembly module
before publishing `index.html`, `speech_examples.json`, the module, and the
audio gallery.

The public API is in `include/abel/tts.hpp`. You can configure sample rate,
pitch, lung pressure, vocal-tract length, and air properties with `VoiceConfig`.
The text front end includes common English words and basic letter-pair
fallbacks; it is not a full English pronunciation dictionary.
