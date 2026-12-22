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

void test_phonemizes_tongue_twisters_and_overrides() {
    const abel::SpeechSynthesizer synth;
    const auto shells = synth.phonemize("She sells seashells by the seashore.");
    bool has_sh = false, has_s = false, has_pause = false;
    for (const auto& p : shells) {
        has_sh |= (p.symbol == "SH");
        has_s |= (p.symbol == "S");
        has_pause |= (p.kind == abel::PhonemeKind::silence);
    }
    assert(has_sh && has_s && has_pause);

    const auto hello = synth.phonemize("Hello");
    const std::vector<std::string> expected{"HH","AH","L","OW"};
    assert(hello.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) assert(hello[i].symbol == expected[i]);

    const auto arp = synth.phonemize("/SH IY1 S EH1 L Z/");
    assert(arp.size() == 6 && arp[0].symbol == "SH" && arp[0].source == "arpabet");

    const auto num = synth.phonemize("42");
    assert(num.size() >= 4 && num[0].symbol == "F");
}

void test_synthesizes_clear_normalized_audio() {
    const abel::SpeechSynthesizer synth;
    const std::vector<std::string> twisters{
        "She sells seashells by the seashore.",
        "Peter Piper picked a peck of pickled peppers.",
        "How much wood would a woodchuck chuck if a woodchuck could chuck wood?",
        "Red lorry, yellow lorry."
    };
    for (const auto& phrase : twisters) {
        const auto res = synth.synthesize_detailed(phrase);
        assert(res.duration_seconds > 0.8F);
        assert(res.peak_amplitude > 0.4F && res.peak_amplitude <= 0.99F);
        assert(res.rms_amplitude > 0.05F);
        for (const float s : res.audio) {
            assert(std::isfinite(s) && s >= -1.0F && s <= 1.0F);
        }
    }
}

void test_multi_gas_air_physics() {
    const abel::SpeechSynthesizer normal;
    const auto a = normal.air_state();
    assert(a.density_kg_m3 > 1.0F && a.density_kg_m3 < 1.35F);
    assert(a.sound_speed_m_s > 330.0F && a.sound_speed_m_s < 360.0F);
    assert(a.acoustic_impedance > 380.0F && a.acoustic_impedance < 460.0F);
    assert(a.reynolds_number > 1000.0F);

    abel::VoiceConfig he_cfg;
    he_cfg.air.helium_fraction = 0.65F;
    const abel::SpeechSynthesizer he(he_cfg);
    assert(he.air_state().sound_speed_m_s > a.sound_speed_m_s * 1.4F);
    assert(he.air_state().density_kg_m3 < a.density_kg_m3 * 0.6F);
    assert(he.air_state().tract_scale_factor > a.tract_scale_factor * 1.4F);

    abel::VoiceConfig hum_cfg;
    hum_cfg.air.relative_humidity = 0.95F;
    assert(abel::SpeechSynthesizer(hum_cfg).air_state().density_kg_m3 < a.density_kg_m3);

    abel::VoiceConfig wind_cfg;
    wind_cfg.air.ambient_wind_m_s = 15.0F;
    assert(abel::SpeechSynthesizer(wind_cfg).air_state().airflow_velocity_m_s < a.airflow_velocity_m_s);

    abel::VoiceConfig zero_g_cfg;
    zero_g_cfg.air.gravity_m_s2 = 0.0F;
    assert(std::abs(abel::SpeechSynthesizer(zero_g_cfg).air_state().subglottal_pressure_pa - a.subglottal_pressure_pa) < 3.0F);
}

void test_presets_and_overrides_are_respected() {
    const abel::SpeechSynthesizer abel_s(abel::SpeechSynthesizer::preset_config(abel::VoicePreset::abel));
    abel::VoiceConfig abigail_cfg = abel::SpeechSynthesizer::preset_config(abel::VoicePreset::abigail);
    assert(abigail_cfg.fundamental_hz > abel_s.config().fundamental_hz);
    abigail_cfg.fundamental_hz = 235.0F;
    const abel::SpeechSynthesizer custom_abigail(abigail_cfg);
    assert(std::abs(custom_abigail.config().fundamental_hz - 235.0F) < 0.01F);
    assert(abel_s.synthesize("Hello") != custom_abigail.synthesize("Hello"));
}

void test_writes_16bit_and_24bit_wav() {
    const abel::SpeechSynthesizer synth;
    const auto audio = synth.synthesize("Test");
    const std::string p16 = "/tmp/abel_test_16.wav";
    const std::string p24 = "/tmp/abel_test_24.wav";
    synth.write_wav(p16, audio, 16);
    synth.write_wav(p24, audio, 24);
    for (const auto& p : {p16, p24}) {
        std::ifstream in(p, std::ios::binary);
        char hdr[12]{};
        in.read(hdr, 12);
        assert(std::string(hdr, 4) == "RIFF" && std::string(hdr + 8, 4) == "WAVE");
        in.close();
        assert(std::remove(p.c_str()) == 0);
    }
}

void test_rejects_invalid_physics() {
    abel::VoiceConfig cfg;
    cfg.air.oxygen_fraction = 0.90F;
    bool rejected = false;
    try { abel::SpeechSynthesizer s(cfg); (void)s; }
    catch (const std::invalid_argument&) { rejected = true; }
    assert(rejected);
}

} // namespace

int main() {
    test_phonemizes_tongue_twisters_and_overrides();
    test_synthesizes_clear_normalized_audio();
    test_multi_gas_air_physics();
    test_presets_and_overrides_are_respected();
    test_writes_16bit_and_24bit_wav();
    test_rejects_invalid_physics();
    std::cout << "All upgraded ABEL TTS tests passed.\n";
    return 0;
}
