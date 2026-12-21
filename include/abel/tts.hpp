#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace abel {

struct AirProperties {
    float temperature_celsius = 22.0F;
    float pressure_pascals = 101325.0F;
    float oxygen_fraction = 0.2095F;
    float relative_humidity = 0.45F;
    float gravity_m_s2 = 9.80665F;
    float airway_vertical_fraction = 0.25F;
    float ambient_wind_m_s = 0.0F;
};

struct AirState {
    float density_kg_m3;
    float sound_speed_m_s;
    float oxygen_partial_pressure_pa;
    float subglottal_pressure_pa;
    float wind_pressure_pa;
    float airflow_velocity_m_s;
};

enum class VoicePreset {
    abel,
    abigail
};

struct VoiceConfig {
    VoicePreset voice = VoicePreset::abel;
    std::uint32_t sample_rate = 44100;
    float fundamental_hz = 118.0F;
    float lung_pressure_pascals = 800.0F;
    float vocal_tract_length_m = 0.17F;
    std::uint32_t noise_seed = 19;
    AirProperties air;
};

enum class PhonemeKind {
    vowel,
    voiced,
    fricative,
    plosive,
    silence
};

struct Phoneme {
    std::string symbol;
    PhonemeKind kind;
    float duration_seconds;
    std::array<float, 3> formants_hz;
    float pitch_scale = 1.0F;
};

class SpeechSynthesizer {
public:
    explicit SpeechSynthesizer(VoiceConfig config = {});

    const VoiceConfig& config() const noexcept;
    AirState air_state() const noexcept;
    std::vector<Phoneme> phonemize(std::string_view text) const;
    std::vector<float> synthesize(std::string_view text) const;
    void write_wav(const std::string& path, const std::vector<float>& audio) const;

private:
    VoiceConfig config_;
    AirState air_state_;
};

} // namespace abel
