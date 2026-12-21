#include "abel/tts.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void test_phonemizes_text_and_pauses() {
    const abel::SpeechSynthesizer synthesizer;
    const std::vector<abel::Phoneme> phonemes = synthesizer.phonemize("Hello, ABEL!");
    assert(!phonemes.empty());
    bool found_vowel = false;
    bool found_pause = false;
    for (const abel::Phoneme& phoneme : phonemes) {
        found_vowel |= phoneme.kind == abel::PhonemeKind::vowel;
        found_pause |= phoneme.kind == abel::PhonemeKind::silence;
    }
    assert(found_vowel);
    assert(found_pause);
    const std::vector<abel::Phoneme> hello = synthesizer.phonemize("Hello");
    const std::vector<std::string> expected{"HH", "AH", "L", "OW"};
    assert(hello.size() == expected.size());
    for (std::size_t index = 0; index < expected.size(); ++index) {
        assert(hello[index].symbol == expected[index]);
    }
    const std::vector<abel::Phoneme> uppercase_digraph = synthesizer.phonemize("SH");
    assert(uppercase_digraph.size() == 1);
    assert(uppercase_digraph.front().symbol == "SH");
}

void test_synthesizes_finite_non_silent_audio() {
    const abel::SpeechSynthesizer synthesizer;
    const std::vector<float> audio = synthesizer.synthesize("Hello, world!");
    assert(audio.size() > synthesizer.config().sample_rate / 2);
    float peak = 0.0F;
    for (const float sample : audio) {
        assert(std::isfinite(sample));
        assert(sample >= -1.0F && sample <= 1.0F);
        peak = std::max(peak, std::abs(sample));
    }
    assert(peak > 0.1F);
    assert(peak < 0.98F);
}

void test_air_physics_are_finite_and_gravity_is_small() {
    const abel::SpeechSynthesizer normal;
    const abel::AirState air = normal.air_state();
    assert(air.density_kg_m3 > 1.0F && air.density_kg_m3 < 1.4F);
    assert(air.sound_speed_m_s > 300.0F && air.sound_speed_m_s < 400.0F);
    assert(air.oxygen_partial_pressure_pa > 20000.0F);
    assert(air.subglottal_pressure_pa > 790.0F);

    abel::VoiceConfig zero_gravity_config;
    zero_gravity_config.air.gravity_m_s2 = 0.0F;
    const abel::SpeechSynthesizer zero_gravity(zero_gravity_config);
    assert(std::abs(zero_gravity.air_state().subglottal_pressure_pa -
                    air.subglottal_pressure_pa) < 1.0F);

    abel::VoiceConfig humid_config;
    humid_config.air.relative_humidity = 0.95F;
    const abel::SpeechSynthesizer humid(humid_config);
    assert(humid.air_state().density_kg_m3 < air.density_kg_m3);

    abel::VoiceConfig windy_config;
    windy_config.air.ambient_wind_m_s = 10.0F;
    const abel::SpeechSynthesizer windy(windy_config);
    assert(windy.air_state().wind_pressure_pa > 0.0F);
    assert(windy.air_state().airflow_velocity_m_s < air.airflow_velocity_m_s);
}

void test_writes_pcm_wave_file() {
    constexpr char path[] = "/tmp/abel_tts_test.wav";
    const abel::SpeechSynthesizer synthesizer;
    const std::vector<float> audio = synthesizer.synthesize("test");
    synthesizer.write_wav(path, audio);

    std::ifstream input(path, std::ios::binary);
    char header[12]{};
    input.read(header, sizeof(header));
    assert(input.gcount() == static_cast<std::streamsize>(sizeof(header)));
    assert(std::string(header, 4) == "RIFF");
    assert(std::string(header + 8, 4) == "WAVE");
    input.close();
    assert(std::remove(path) == 0);
}

void test_rejects_invalid_air() {
    abel::VoiceConfig config;
    config.air.oxygen_fraction = 1.0F;
    bool rejected = false;
    try {
        abel::SpeechSynthesizer synthesizer(config);
        (void)synthesizer;
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

void test_abigail_voice_is_higher_and_brighter() {
    const abel::SpeechSynthesizer abel;
    abel::VoiceConfig config;
    config.voice = abel::VoicePreset::abigail;
    const abel::SpeechSynthesizer abigail(config);
    assert(abigail.config().fundamental_hz > abel.config().fundamental_hz);
    assert(abigail.config().vocal_tract_length_m < abel.config().vocal_tract_length_m);

    const std::vector<float> abel_audio = abel.synthesize("Hello");
    const std::vector<float> abigail_audio = abigail.synthesize("Hello");
    assert(abel_audio.size() == abigail_audio.size());
    assert(abel_audio != abigail_audio);
}

} // namespace

int main() {
    test_phonemizes_text_and_pauses();
    test_synthesizes_finite_non_silent_audio();
    test_air_physics_are_finite_and_gravity_is_small();
    test_writes_pcm_wave_file();
    test_rejects_invalid_air();
    test_abigail_voice_is_higher_and_brighter();
    std::cout << "All ABEL TTS tests passed.\n";
}
