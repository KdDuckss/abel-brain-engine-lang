#include "abel/tts.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <fstream>
#include <limits>
#include <random>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace abel {
namespace {

constexpr float pi = 3.14159265358979323846F;
constexpr float gas_constant_air = 287.05F;
constexpr float gas_constant_water_vapor = 461.5F;
constexpr float gamma_air = 1.4F;
constexpr float reference_sound_speed = 343.2F;
constexpr float output_calibration_gain = 3.0F;
constexpr std::size_t maximum_speech_seconds = 5U * 60U;

struct Resonator {
    float radius = 0.0F;
    float cosine = 0.0F;
    float gain = 0.0F;
    float previous = 0.0F;
    float previous_previous = 0.0F;
    float input_previous = 0.0F;
    float input_previous_previous = 0.0F;

    void tune(const float frequency_hz, const float bandwidth_hz, const float sample_rate) {
        const float safe_frequency = std::clamp(frequency_hz, 80.0F, sample_rate * 0.45F);
        radius = std::exp(-pi * bandwidth_hz / sample_rate);
        cosine = std::cos(2.0F * pi * safe_frequency / sample_rate);
        gain = 1.0F - radius;
    }

    float process(const float input) {
        const float output = gain * (input - input_previous_previous) +
            2.0F * radius * cosine * previous -
            radius * radius * previous_previous;
        previous_previous = previous;
        previous = output;
        input_previous_previous = input_previous;
        input_previous = input;
        return output;
    }
};

float glottal_flow(const float phase, const float open_quotient) {
    const float return_quotient = 0.20F;
    if (phase < open_quotient) {
        return 0.5F * (1.0F - std::cos(pi * phase / open_quotient));
    }
    if (phase < open_quotient + return_quotient) {
        const float return_phase = (phase - open_quotient) / return_quotient;
        const float closing = std::cos(0.5F * pi * return_phase);
        return closing * closing;
    }
    return 0.0F;
}

Phoneme make_phoneme(
    std::string symbol,
    const PhonemeKind kind,
    const float duration,
    const std::array<float, 3> formants = {500.0F, 1500.0F, 2500.0F},
    const float pitch_scale = 1.0F) {
    return {std::move(symbol), kind, duration, formants, pitch_scale};
}

Phoneme vowel(const char letter) {
    switch (letter) {
    case 'a': return make_phoneme("AE", PhonemeKind::vowel, 0.12F, {800.0F, 1400.0F, 2600.0F});
    case 'e': return make_phoneme("EH", PhonemeKind::vowel, 0.11F, {530.0F, 1840.0F, 2480.0F});
    case 'i': return make_phoneme("IH", PhonemeKind::vowel, 0.10F, {390.0F, 1990.0F, 2550.0F});
    case 'o': return make_phoneme("OW", PhonemeKind::vowel, 0.12F, {500.0F, 1000.0F, 2500.0F});
    default:  return make_phoneme("UH", PhonemeKind::vowel, 0.10F, {440.0F, 1100.0F, 2300.0F});
    }
}

Phoneme consonant(const char letter) {
    switch (letter) {
    case 'p': return make_phoneme("P", PhonemeKind::plosive, 0.075F);
    case 'b': return make_phoneme("B", PhonemeKind::plosive, 0.075F, {250.0F, 1000.0F, 2200.0F});
    case 't': return make_phoneme("T", PhonemeKind::plosive, 0.070F);
    case 'd': return make_phoneme("D", PhonemeKind::plosive, 0.070F, {300.0F, 1200.0F, 2300.0F});
    case 'k': return make_phoneme("K", PhonemeKind::plosive, 0.080F);
    case 'g': return make_phoneme("G", PhonemeKind::plosive, 0.080F, {300.0F, 1300.0F, 2400.0F});
    case 'f': return make_phoneme("F", PhonemeKind::fricative, 0.095F, {400.0F, 1300.0F, 3000.0F});
    case 'v': return make_phoneme("V", PhonemeKind::voiced, 0.095F, {400.0F, 1300.0F, 2800.0F});
    case 's': return make_phoneme("S", PhonemeKind::fricative, 0.105F, {300.0F, 4000.0F, 7500.0F});
    case 'z': return make_phoneme("Z", PhonemeKind::voiced, 0.105F, {300.0F, 3500.0F, 6500.0F});
    case 'h': return make_phoneme("H", PhonemeKind::fricative, 0.075F, {500.0F, 1500.0F, 2500.0F});
    case 'm': return make_phoneme("M", PhonemeKind::voiced, 0.095F, {250.0F, 1000.0F, 2200.0F});
    case 'n': return make_phoneme("N", PhonemeKind::voiced, 0.090F, {300.0F, 1500.0F, 2500.0F});
    case 'l': return make_phoneme("L", PhonemeKind::voiced, 0.085F, {400.0F, 1200.0F, 2800.0F});
    case 'r': return make_phoneme("R", PhonemeKind::voiced, 0.095F, {400.0F, 1300.0F, 1700.0F});
    case 'w': return make_phoneme("W", PhonemeKind::voiced, 0.080F, {300.0F, 700.0F, 2200.0F});
    case 'y': return make_phoneme("Y", PhonemeKind::voiced, 0.075F, {300.0F, 2200.0F, 3000.0F});
    case 'c': return make_phoneme("K", PhonemeKind::plosive, 0.080F);
    case 'j': return make_phoneme("JH", PhonemeKind::voiced, 0.090F, {400.0F, 1800.0F, 2600.0F});
    case 'q': return make_phoneme("K", PhonemeKind::plosive, 0.080F);
    case 'x': return make_phoneme("KS", PhonemeKind::fricative, 0.100F, {300.0F, 3000.0F, 6000.0F});
    default:  return make_phoneme("TH", PhonemeKind::fricative, 0.090F, {400.0F, 1800.0F, 4000.0F});
    }
}

Phoneme phoneme_from_code(const std::string_view code) {
    if (code == "AA") return make_phoneme("AA", PhonemeKind::vowel, 0.13F, {700.0F, 1220.0F, 2600.0F});
    if (code == "AE") return make_phoneme("AE", PhonemeKind::vowel, 0.12F, {660.0F, 1720.0F, 2410.0F});
    if (code == "AH") return make_phoneme("AH", PhonemeKind::vowel, 0.10F, {500.0F, 1500.0F, 2500.0F});
    if (code == "AO") return make_phoneme("AO", PhonemeKind::vowel, 0.13F, {570.0F, 840.0F, 2410.0F});
    if (code == "AW") return make_phoneme("AW", PhonemeKind::vowel, 0.15F, {600.0F, 1100.0F, 2400.0F});
    if (code == "AY") return make_phoneme("AY", PhonemeKind::vowel, 0.15F, {600.0F, 1900.0F, 2600.0F});
    if (code == "EH") return make_phoneme("EH", PhonemeKind::vowel, 0.11F, {530.0F, 1840.0F, 2480.0F});
    if (code == "ER") return make_phoneme("ER", PhonemeKind::vowel, 0.13F, {490.0F, 1350.0F, 1690.0F});
    if (code == "EY") return make_phoneme("EY", PhonemeKind::vowel, 0.15F, {500.0F, 1900.0F, 2700.0F});
    if (code == "IH") return make_phoneme("IH", PhonemeKind::vowel, 0.10F, {390.0F, 1990.0F, 2550.0F});
    if (code == "IY") return make_phoneme("IY", PhonemeKind::vowel, 0.15F, {300.0F, 2300.0F, 3000.0F});
    if (code == "OW") return make_phoneme("OW", PhonemeKind::vowel, 0.14F, {500.0F, 1000.0F, 2500.0F});
    if (code == "OY") return make_phoneme("OY", PhonemeKind::vowel, 0.15F, {450.0F, 1100.0F, 2600.0F});
    if (code == "UH") return make_phoneme("UH", PhonemeKind::vowel, 0.10F, {440.0F, 1100.0F, 2300.0F});
    if (code == "UW") return make_phoneme("UW", PhonemeKind::vowel, 0.15F, {350.0F, 900.0F, 2200.0F});
    if (code == "CH") return make_phoneme("CH", PhonemeKind::fricative, 0.10F, {350.0F, 2200.0F, 4300.0F});
    if (code == "SH") return make_phoneme("SH", PhonemeKind::fricative, 0.11F, {350.0F, 2200.0F, 4300.0F});
    if (code == "TH") return make_phoneme("TH", PhonemeKind::fricative, 0.10F, {400.0F, 1800.0F, 4000.0F});
    if (code == "DH") return make_phoneme("DH", PhonemeKind::voiced, 0.09F, {400.0F, 1800.0F, 3000.0F});
    if (code == "NG") return make_phoneme("NG", PhonemeKind::voiced, 0.09F, {300.0F, 1500.0F, 2500.0F});
    if (code == "JH") return make_phoneme("JH", PhonemeKind::voiced, 0.09F, {400.0F, 1800.0F, 2600.0F});
    if (code == "HH") {
        Phoneme phoneme = consonant('h');
        phoneme.symbol = "HH";
        return phoneme;
    }
    if (code.size() == 1) {
        const char letter = static_cast<char>(
            std::tolower(static_cast<unsigned char>(code.front())));
        return letter == 'a' || letter == 'e' || letter == 'i' ||
               letter == 'o' || letter == 'u'
            ? vowel(letter)
            : consonant(letter);
    }
    return make_phoneme(std::string(code), PhonemeKind::voiced, 0.08F);
}

const std::unordered_map<std::string, std::vector<std::string>>& pronunciation_dictionary() {
    static const std::unordered_map<std::string, std::vector<std::string>> dictionary{
        {"a", {"AH"}}, {"abel", {"EY", "B", "AH", "L"}}, {"about", {"AH", "B", "AW", "T"}},
        {"and", {"AE", "N", "D"}}, {"are", {"AA", "R"}}, {"audio", {"AO", "D", "IY", "OW"}},
        {"be", {"B", "IY"}}, {"can", {"K", "AE", "N"}}, {"code", {"K", "OW", "D"}},
        {"day", {"D", "EY"}}, {"do", {"D", "UW"}}, {"for", {"F", "AO", "R"}},
        {"good", {"G", "UH", "D"}}, {"have", {"HH", "AE", "V"}}, {"hear", {"HH", "IH", "R"}},
        {"hello", {"HH", "AH", "L", "OW"}}, {"help", {"HH", "EH", "L", "P"}},
        {"i", {"AY"}}, {"is", {"IH", "Z"}}, {"it", {"IH", "T"}}, {"like", {"L", "AY", "K"}},
        {"make", {"M", "EY", "K"}}, {"my", {"M", "AY"}}, {"name", {"N", "EY", "M"}},
        {"no", {"N", "OW"}}, {"of", {"AH", "V"}}, {"one", {"W", "AH", "N"}},
        {"please", {"P", "L", "IY", "Z"}}, {"real", {"R", "IY", "L"}}, {"say", {"S", "EY"}},
        {"see", {"S", "IY"}}, {"sound", {"S", "AW", "N", "D"}},
        {"speaking", {"S", "P", "IY", "K", "IH", "NG"}}, {"speech", {"S", "P", "IY", "CH"}},
        {"text", {"T", "EH", "K", "S", "T"}}, {"thank", {"TH", "AE", "NG", "K"}},
        {"thanks", {"TH", "AE", "NG", "K", "S"}}, {"that", {"DH", "AE", "T"}},
        {"the", {"DH", "AH"}}, {"there", {"DH", "EH", "R"}}, {"this", {"DH", "IH", "S"}},
        {"to", {"T", "UW"}}, {"two", {"T", "UW"}}, {"voice", {"V", "OY", "S"}},
        {"was", {"W", "AH", "Z"}}, {"we", {"W", "IY"}}, {"what", {"W", "AH", "T"}},
        {"world", {"W", "ER", "L", "D"}}, {"yes", {"Y", "EH", "S"}},
        {"you", {"Y", "UW"}}
    };
    return dictionary;
}

bool starts_with(const std::string_view text, const std::size_t offset, const std::string_view prefix) {
    return offset + prefix.size() <= text.size() && text.substr(offset, prefix.size()) == prefix;
}

void write_u16(std::ostream& output, const std::uint16_t value) {
    const char bytes[2]{
        static_cast<char>(value & 0xffU),
        static_cast<char>((value >> 8U) & 0xffU)};
    output.write(bytes, sizeof(bytes));
}

void write_u32(std::ostream& output, const std::uint32_t value) {
    const char bytes[4]{
        static_cast<char>(value & 0xffU),
        static_cast<char>((value >> 8U) & 0xffU),
        static_cast<char>((value >> 16U) & 0xffU),
        static_cast<char>((value >> 24U) & 0xffU)};
    output.write(bytes, sizeof(bytes));
}

} // namespace

SpeechSynthesizer::SpeechSynthesizer(VoiceConfig config)
    : config_(std::move(config)), air_state_{} {
    if (config_.voice == VoicePreset::abigail) {
        config_.fundamental_hz = 195.0F;
        config_.vocal_tract_length_m = 0.155F;
    }

    const AirProperties& air = config_.air;
    if (config_.sample_rate < 8000 || config_.sample_rate > 192000 ||
        !std::isfinite(config_.fundamental_hz) || config_.fundamental_hz < 50.0F ||
        config_.fundamental_hz > 400.0F ||
        !std::isfinite(config_.lung_pressure_pascals) || config_.lung_pressure_pascals <= 0.0F ||
        !std::isfinite(config_.vocal_tract_length_m) || config_.vocal_tract_length_m < 0.10F ||
        config_.vocal_tract_length_m > 0.25F ||
        !std::isfinite(air.temperature_celsius) || air.temperature_celsius < -40.0F ||
        air.temperature_celsius > 60.0F ||
        !std::isfinite(air.pressure_pascals) || air.pressure_pascals < 30000.0F ||
        air.pressure_pascals > 120000.0F ||
        !std::isfinite(air.oxygen_fraction) || air.oxygen_fraction < 0.10F ||
        air.oxygen_fraction > 0.40F ||
        !std::isfinite(air.relative_humidity) || air.relative_humidity < 0.0F ||
        air.relative_humidity > 1.0F ||
        !std::isfinite(air.gravity_m_s2) || air.gravity_m_s2 < 0.0F ||
        air.gravity_m_s2 > 30.0F ||
        !std::isfinite(air.airway_vertical_fraction) ||
        air.airway_vertical_fraction < -1.0F || air.airway_vertical_fraction > 1.0F ||
        !std::isfinite(air.ambient_wind_m_s) ||
        air.ambient_wind_m_s < 0.0F || air.ambient_wind_m_s > 40.0F) {
        throw std::invalid_argument("Voice and air settings are outside supported physical ranges");
    }

    const float temperature_kelvin = air.temperature_celsius + 273.15F;
    const float saturation_vapor_pressure = 610.94F * std::exp(
        17.625F * air.temperature_celsius / (air.temperature_celsius + 243.04F));
    const float vapor_pressure = std::min(
        saturation_vapor_pressure * air.relative_humidity,
        air.pressure_pascals * 0.10F);
    const float dry_air_pressure = air.pressure_pascals - vapor_pressure;
    const float density =
        dry_air_pressure / (gas_constant_air * temperature_kelvin) +
        vapor_pressure / (gas_constant_water_vapor * temperature_kelvin);
    const float mixture_gas_constant =
        (dry_air_pressure * gas_constant_air +
         vapor_pressure * gas_constant_water_vapor) / air.pressure_pascals;
    const float sound_speed = std::sqrt(gamma_air * mixture_gas_constant * temperature_kelvin);
    const float hydrostatic_drop = density * air.gravity_m_s2 *
        config_.vocal_tract_length_m * air.airway_vertical_fraction;
    const float wind_pressure = 0.5F * density *
        air.ambient_wind_m_s * air.ambient_wind_m_s;
    const float subglottal_pressure = std::max(
        0.0F,
        config_.lung_pressure_pascals - hydrostatic_drop - wind_pressure);
    const float airflow_velocity = std::sqrt(2.0F * subglottal_pressure / density);
    air_state_ = {
        density,
        sound_speed,
        dry_air_pressure * air.oxygen_fraction,
        subglottal_pressure,
        wind_pressure,
        airflow_velocity};
}

const VoiceConfig& SpeechSynthesizer::config() const noexcept {
    return config_;
}

AirState SpeechSynthesizer::air_state() const noexcept {
    return air_state_;
}

std::vector<Phoneme> SpeechSynthesizer::phonemize(const std::string_view text) const {
    if (text.size() > 100000U) {
        throw std::length_error("Text input exceeds the 100,000-byte limit");
    }
    std::string normalized;
    normalized.reserve(text.size());
    for (const unsigned char character : text) {
        normalized.push_back(static_cast<char>(std::tolower(character)));
    }

    std::vector<Phoneme> phonemes;
    const auto append_spelling = [&phonemes](const std::string_view word) {
        for (std::size_t offset = 0; offset < word.size();) {
            std::string_view code;
            std::size_t consumed = 1;
            if (starts_with(word, offset, "sh")) code = "SH", consumed = 2;
            else if (starts_with(word, offset, "ch")) code = "CH", consumed = 2;
            else if (starts_with(word, offset, "th")) code = "TH", consumed = 2;
            else if (starts_with(word, offset, "ph")) code = "F", consumed = 2;
            else if (starts_with(word, offset, "ng")) code = "NG", consumed = 2;
            else if (starts_with(word, offset, "ck")) code = "K", consumed = 2;
            else if (starts_with(word, offset, "qu")) {
                phonemes.push_back(phoneme_from_code("K"));
                phonemes.push_back(phoneme_from_code("W"));
                offset += 2;
                continue;
            } else if (starts_with(word, offset, "ee") || starts_with(word, offset, "ea")) {
                code = "IY";
                consumed = 2;
            } else if (starts_with(word, offset, "oo")) {
                code = "UW";
                consumed = 2;
            } else if (starts_with(word, offset, "ay") || starts_with(word, offset, "ai")) {
                code = "EY";
                consumed = 2;
            } else if (starts_with(word, offset, "ow") || starts_with(word, offset, "ou")) {
                code = "AW";
                consumed = 2;
            } else {
                const char letter = word[offset];
                if (letter == 'y' && offset + 1 == word.size()) {
                    code = "IY";
                } else {
                    code = word.substr(offset, 1);
                }
            }
            phonemes.push_back(phoneme_from_code(code));
            offset += consumed;
        }
    };

    const auto& dictionary = pronunciation_dictionary();
    for (std::size_t index = 0; index < normalized.size();) {
        const unsigned char raw = static_cast<unsigned char>(normalized[index]);
        const char current = normalized[index];
        if (std::isspace(raw) != 0) {
            if (phonemes.empty() || phonemes.back().kind != PhonemeKind::silence) {
                phonemes.push_back(make_phoneme(" ", PhonemeKind::silence, 0.085F));
            }
            ++index;
            continue;
        }
        if (current == '.' || current == '!' || current == '?') {
            phonemes.push_back(make_phoneme("pause", PhonemeKind::silence, 0.24F));
            ++index;
            continue;
        }
        if (current == ',' || current == ';' || current == ':') {
            phonemes.push_back(make_phoneme("pause", PhonemeKind::silence, 0.14F));
            ++index;
            continue;
        }
        if (std::isalpha(raw) == 0) {
            ++index;
            continue;
        }

        std::size_t end = index + 1;
        while (end < normalized.size() &&
               std::isalpha(static_cast<unsigned char>(normalized[end])) != 0) {
            ++end;
        }
        const std::string word = normalized.substr(index, end - index);
        const auto pronunciation = dictionary.find(word);
        if (pronunciation == dictionary.end()) {
            append_spelling(word);
        } else {
            for (const std::string& code : pronunciation->second) {
                phonemes.push_back(phoneme_from_code(code));
            }
        }
        index = end;
    }
    return phonemes;
}

std::vector<float> SpeechSynthesizer::synthesize(const std::string_view text) const {
    const std::vector<Phoneme> phonemes = phonemize(text);
    std::size_t sample_count = 0;
    const std::size_t maximum_audio_samples =
        maximum_speech_seconds * static_cast<std::size_t>(config_.sample_rate);
    for (const Phoneme& phoneme : phonemes) {
        const std::size_t duration_samples = static_cast<std::size_t>(
            std::ceil(phoneme.duration_seconds * static_cast<float>(config_.sample_rate)));
        if (duration_samples > maximum_audio_samples - sample_count) {
            throw std::length_error("Generated speech exceeds the five-minute limit");
        }
        sample_count += duration_samples;
    }
    if (sample_count == 0) {
        return {};
    }

    std::vector<float> audio;
    audio.reserve(sample_count);
    std::mt19937 random(config_.noise_seed);
    std::normal_distribution<float> turbulence(0.0F, 1.0F);
    float phase = 0.0F;
    float previous_glottal_flow = 0.0F;
    float elapsed = 0.0F;
    const float sample_rate = static_cast<float>(config_.sample_rate);
    const float oxygen_factor = std::clamp(
        std::sqrt(config_.air.oxygen_fraction / 0.2095F),
        0.70F,
        1.30F);
    const float flow_scale = std::clamp(air_state_.airflow_velocity_m_s / 40.0F, 0.0F, 1.5F);
    const float density_scale = std::clamp(air_state_.density_kg_m3 / 1.20F, 0.6F, 1.4F);
    const float tract_scale = std::clamp(
        (air_state_.sound_speed_m_s / reference_sound_speed) *
            (0.17F / config_.vocal_tract_length_m),
        0.65F,
        1.35F);
    const float open_quotient = 0.62F;
    const float attack_seconds = 0.003F;
    Resonator first;
    Resonator second;
    Resonator third;
    first.tune(500.0F * tract_scale, 100.0F, sample_rate);
    second.tune(1500.0F * tract_scale, 140.0F, sample_rate);
    third.tune(2500.0F * tract_scale, 200.0F, sample_rate);

    for (const Phoneme& phoneme : phonemes) {
        const std::size_t duration_samples = static_cast<std::size_t>(
            std::ceil(phoneme.duration_seconds * sample_rate));
        if (phoneme.kind == PhonemeKind::silence) {
            for (std::size_t i = 0; i < duration_samples; ++i) {
                const float tail =
                    0.65F * first.process(0.0F) +
                    0.27F * second.process(0.0F) +
                    0.08F * third.process(0.0F);
                audio.push_back(std::tanh(tail * output_calibration_gain));
            }
            elapsed += phoneme.duration_seconds;
            continue;
        }

        first.tune(phoneme.formants_hz[0] * tract_scale, 100.0F, sample_rate);
        second.tune(phoneme.formants_hz[1] * tract_scale, 140.0F, sample_rate);
        third.tune(phoneme.formants_hz[2] * tract_scale, 200.0F, sample_rate);

        for (std::size_t i = 0; i < duration_samples; ++i) {
            const float local_time = static_cast<float>(i) / sample_rate;
            const float remaining_time =
                phoneme.duration_seconds - local_time;
            float envelope = std::min(
                1.0F,
                std::min(local_time / attack_seconds, remaining_time / attack_seconds));
            envelope = std::clamp(envelope, 0.0F, 1.0F);

            const float pitch_wobble =
                1.0F + 0.012F * std::sin(2.0F * pi * 5.2F * (elapsed + local_time));
            const float frequency = config_.fundamental_hz *
                phoneme.pitch_scale * pitch_wobble;
            phase += frequency / sample_rate;
            if (phase >= 1.0F) {
                phase -= std::floor(phase);
            }

            const bool voiced_plosive =
                phoneme.symbol == "B" || phoneme.symbol == "D" || phoneme.symbol == "G";
            const bool voiced = phoneme.kind == PhonemeKind::vowel ||
                phoneme.kind == PhonemeKind::voiced || voiced_plosive;
            float glottal_source = 0.0F;
            const float current_glottal_flow = glottal_flow(phase, open_quotient);
            if (voiced) {
                glottal_source =
                    (current_glottal_flow - previous_glottal_flow) *
                    (sample_rate / frequency) * 0.12F;
                glottal_source *= oxygen_factor * flow_scale * density_scale;
            }
            previous_glottal_flow = current_glottal_flow;

            float source = glottal_source;
            if (phoneme.kind == PhonemeKind::plosive) {
                const float closure_seconds = phoneme.duration_seconds * 0.48F;
                const float release_seconds = closure_seconds + 0.007F;
                if (local_time < closure_seconds) {
                    source *= 0.06F;
                } else if (local_time < release_seconds) {
                    source += turbulence(random) * 1.1F * flow_scale;
                } else {
                    source += turbulence(random) * 0.08F * flow_scale;
                }
            } else if (phoneme.kind == PhonemeKind::fricative) {
                source += turbulence(random) * 0.85F * flow_scale * density_scale;
            } else if (phoneme.kind == PhonemeKind::voiced) {
                source += turbulence(random) * 0.035F * flow_scale;
            }

            const float formant_signal =
                0.65F * first.process(source) +
                0.27F * second.process(source) +
                0.08F * third.process(source);
            const float sample = std::tanh(
                formant_signal * envelope * 0.8F * output_calibration_gain);
            if (!std::isfinite(sample)) {
                throw std::runtime_error("Speech synthesis produced a non-finite audio sample");
            }
            audio.push_back(sample);
        }
        elapsed += phoneme.duration_seconds;
    }

    return audio;
}

void SpeechSynthesizer::write_wav(const std::string& path, const std::vector<float>& audio) const {
    constexpr std::uint32_t bytes_per_sample = 2;
    const std::uint64_t data_bytes_64 =
        static_cast<std::uint64_t>(audio.size()) * bytes_per_sample;
    if (data_bytes_64 > std::numeric_limits<std::uint32_t>::max() - 36U) {
        throw std::length_error("Audio is too large for a standard WAV file");
    }
    const std::uint32_t data_bytes = static_cast<std::uint32_t>(data_bytes_64);

    std::ofstream output(path, std::ios::binary);
    if (!output) {
        throw std::runtime_error("Could not open output WAV file: " + path);
    }
    output.write("RIFF", 4);
    write_u32(output, 36U + data_bytes);
    output.write("WAVE", 4);
    output.write("fmt ", 4);
    write_u32(output, 16U);
    write_u16(output, 1U);
    write_u16(output, 1U);
    write_u32(output, config_.sample_rate);
    write_u32(output, config_.sample_rate * bytes_per_sample);
    write_u16(output, static_cast<std::uint16_t>(bytes_per_sample));
    write_u16(output, 16U);
    output.write("data", 4);
    write_u32(output, data_bytes);

    for (const float sample : audio) {
        if (!std::isfinite(sample)) {
            throw std::invalid_argument("WAV audio samples must be finite");
        }
        const float clipped = std::clamp(sample, -1.0F, 1.0F);
        const auto pcm = static_cast<std::int16_t>(
            std::lrint(clipped * (clipped < 0.0F ? 32768.0F : 32767.0F)));
        write_u16(output, static_cast<std::uint16_t>(pcm));
    }
    if (!output) {
        throw std::runtime_error("Failed while writing WAV file: " + path);
    }
}

} // namespace abel
