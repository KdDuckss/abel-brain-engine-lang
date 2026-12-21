#include "abel/tts.hpp"

#include <emscripten/bind.h>

#include <stdexcept>
#include <string>
#include <vector>

namespace {

std::vector<float> synthesize_text(const std::string& text, const std::string& voice_name) {
    abel::VoiceConfig config;
    if (voice_name == "abel") {
        config.voice = abel::VoicePreset::abel;
    } else if (voice_name == "abigail") {
        config.voice = abel::VoicePreset::abigail;
    } else {
        throw std::invalid_argument("Voice must be abel or abigail");
    }
    const abel::SpeechSynthesizer synthesizer(config);
    return synthesizer.synthesize(text);
}

} // namespace

EMSCRIPTEN_BINDINGS(abel_speech) {
    emscripten::register_vector<float>("FloatVector");
    emscripten::function("synthesizeText", &synthesize_text);
}
