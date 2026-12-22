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
    float helium_fraction = 0.0F;
    float relative_humidity = 0.45F;
    float gravity_m_s2 = 9.80665F;
    float airway_vertical_fraction = 0.25F;
    float ambient_wind_m_s = 0.0F;
    float room_reverb = 0.06F;
};

struct AirState {
    float density_kg_m3 = 0.0F;
    float sound_speed_m_s = 0.0F;
    float molar_mass_g_mol = 0.0F;
    float gamma_mix = 1.4F;
    float dynamic_viscosity_pa_s = 0.0F;
    float acoustic_impedance = 0.0F;
    float oxygen_partial_pressure_pa = 0.0F;
    float helium_partial_pressure_pa = 0.0F;
    float hydrostatic_drop_pa = 0.0F;
    float wind_pressure_pa = 0.0F;
    float subglottal_pressure_pa = 0.0F;
    float airflow_velocity_m_s = 0.0F;
    float reynolds_number = 0.0F;
    float tract_scale_factor = 1.0F;
    float bandwidth_scale_factor = 1.0F;
    bool flow_warning = false;
};

enum class VoicePreset {
    abel,
    abigail,
    baritone,
    tenor,
    soprano,
    robot_classic,
    custom
};

struct VoiceConfig {
    VoicePreset voice = VoicePreset::abel;
    std::uint32_t sample_rate = 44100;
    float fundamental_hz = 122.0F;
    float lung_pressure_pascals = 850.0F;
    float vocal_tract_length_m = 0.168F;
    float speech_rate = 1.0F;        // 0.4 - 2.5
    float articulation = 0.78F;      // 0.0 - 1.0 (consonant crispness & glide speed)
    float roboticity = 0.72F;        // 0.0 - 1.0 (iconic robotic pitch-lock & edge)
    float breathiness = 0.08F;       // 0.0 - 1.0 (aspiration / glottal noise)
    float nasality = 1.0F;           // 0.0 - 1.5 (nasal murmur coupling)
    float intonation_depth = 0.65F;  // 0.0 - 1.5 (prosody & question rise)
    float open_quotient = 0.56F;     // 0.35 - 0.78 (glottal open phase)
    std::uint32_t noise_seed = 19;
    AirProperties air;
};

enum class PhonemeKind {
    vowel,
    diphthong,
    nasal,
    liquid,
    voiced_fric,
    fricative,
    affricate,
    plosive,
    aspiration,
    silence
};

struct Phoneme {
    std::string symbol;
    std::string word;
    PhonemeKind kind = PhonemeKind::silence;
    float duration_seconds = 0.0F;
    std::array<float, 3> formants_hz{500.0F, 1500.0F, 2500.0F};
    std::array<float, 3> end_formants_hz{500.0F, 1500.0F, 2500.0F};
    std::array<float, 3> bandwidths_hz{75.0F, 100.0F, 140.0F};
    std::array<float, 2> frication_hz{0.0F, 0.0F};
    std::array<float, 2> frication_bw_hz{200.0F, 200.0F};
    float frication_gain = 0.0F;
    float locus_f2_hz = -1.0F; // < 0 means none
    bool voiced = false;
    int stress = 0;            // 0 = unstressed, 1 = primary, 2 = secondary
    float pitch_scale = 1.0F;
    std::string source = "rules"; // dict | rules | arpabet | pause
};

struct PhonemeTiming {
    std::string symbol;
    std::string word;
    PhonemeKind kind = PhonemeKind::silence;
    int stress = 0;
    float start_seconds = 0.0F;
    float end_seconds = 0.0F;
    std::array<float, 3> formants_hz{0.0F, 0.0F, 0.0F};
    std::string source;
};

struct SynthesisOutput {
    std::vector<float> audio;
    std::vector<PhonemeTiming> phonemes;
    AirState air_state;
    float peak_amplitude = 0.0F;
    float rms_amplitude = 0.0F;
    float duration_seconds = 0.0F;
};

class SpeechSynthesizer {
public:
    explicit SpeechSynthesizer(VoiceConfig config = {});

    // Returns recommended defaults for a preset without overwriting caller overrides later.
    static VoiceConfig preset_config(VoicePreset preset);
    static VoicePreset parse_voice(std::string_view name);
    static std::string_view voice_name(VoicePreset preset);
    static std::string_view kind_name(PhonemeKind kind);
    static std::vector<VoicePreset> list_presets();

    const VoiceConfig& config() const noexcept;
    AirState air_state() const noexcept;
    std::vector<Phoneme> phonemize(std::string_view text) const;
    std::vector<float> synthesize(std::string_view text) const;
    SynthesisOutput synthesize_detailed(std::string_view text) const;
    void write_wav(const std::string& path, const std::vector<float>& audio,
                   std::uint16_t bits_per_sample = 16) const;

private:
    VoiceConfig config_;
    AirState air_state_;
};

} // namespace abel
