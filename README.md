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

Open `index.html` to listen to 16 generated examples. Rebuild them after
changing the synthesizer with:

```sh
bash scripts/generate_examples.sh
```

The public API is in `include/abel/tts.hpp`. You can configure sample rate,
pitch, lung pressure, vocal-tract length, and air properties with `VoiceConfig`.
The text front end includes common English words and basic letter-pair
fallbacks; it is not a full English pronunciation dictionary.
