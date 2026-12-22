#include "abel/tts.hpp"

#include <exception>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <string>

namespace {

void print_help() {
    std::cout << "ABEL physical speech synthesizer\n"
              << "Usage: abel [options]\n\n"
              << "Input & Output:\n"
              << "  --say \"text\"         Text to speak (supports /ARPABET/ blocks)\n"
              << "  --stdin               Read text to speak from standard input\n"
              << "  --output <path>       Output WAV path (default: speech.wav)\n"
              << "  --bit-depth <16|24>   PCM bit depth (default: 16)\n"
              << "  --phonemes            Print phoneme timing breakdown\n"
              << "  --json-meta           Print air physics telemetry as JSON\n"
              << "  --list-voices         List available voice presets\n\n"
              << "Voice Controls:\n"
              << "  --voice <name>        abel|abigail|baritone|tenor|soprano|robot_classic\n"
              << "  --rate <0.4..2.5>     Speech rate multiplier (default: 1.0)\n"
              << "  --pitch <50..420>     Fundamental pitch in Hz\n"
              << "  --tract <0.09..0.26>  Vocal tract length in meters\n"
              << "  --robotic <0..1>      Robotic pitch-lock & metallic edge\n"
              << "  --articulation <0..1> Consonant crispness & transition speed\n"
              << "  --breath <0..1>       Aspiration noise level\n"
              << "  --nasality <0..1.5>   Nasal murmur coupling\n"
              << "  --intonation <0..1.5> Prosodic pitch contour depth\n\n"
              << "Atmospheric Gas Physics:\n"
              << "  --temp <-40..60>      Air temperature (Celsius)\n"
              << "  --pressure <pa>       Ambient barometric pressure (Pa)\n"
              << "  --oxygen <0.1..0.45>  Oxygen mole fraction\n"
              << "  --helium <0..0.85>    Helium mole fraction\n"
              << "  --humidity <0..1>     Relative humidity\n"
              << "  --gravity <0..30>     Gravity (m/s^2)\n"
              << "  --wind <0..45>        Ambient headwind (m/s)\n"
              << "  --reverb <0..0.45>    Early room reflection mix\n";
}

float parse_float(const char* value, const std::string& flag) {
    try {
        return std::stof(value);
    } catch (...) {
        throw std::invalid_argument("Invalid number for " + flag + ": " + value);
    }
}

} // namespace

int main(const int argc, char* argv[]) {
    try {
        if (argc == 1) { print_help(); return 0; }

        std::string text;
        std::string output_path = "speech.wav";
        std::uint16_t bit_depth = 16;
        bool use_stdin = false;
        bool show_phonemes = false;
        bool json_meta = false;

        // First pass: resolve voice preset so explicit flags override preset defaults cleanly.
        abel::VoicePreset preset = abel::VoicePreset::abel;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--help" || arg == "-h") { print_help(); return 0; }
            if (arg == "--list-voices") {
                for (const auto v : abel::SpeechSynthesizer::list_presets()) {
                    std::cout << abel::SpeechSynthesizer::voice_name(v) << '\n';
                }
                return 0;
            }
            if (arg == "--voice" && i + 1 < argc) {
                preset = abel::SpeechSynthesizer::parse_voice(argv[++i]);
            }
        }

        abel::VoiceConfig config = abel::SpeechSynthesizer::preset_config(preset);
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            auto require_next = [&]() -> const char* {
                if (i + 1 >= argc) throw std::invalid_argument("Missing value for " + arg);
                return argv[++i];
            };

            if (arg == "--voice") { ++i; }
            else if (arg == "--say") { text = require_next(); }
            else if (arg == "--stdin") { use_stdin = true; }
            else if (arg == "--output") { output_path = require_next(); }
            else if (arg == "--bit-depth") { bit_depth = static_cast<std::uint16_t>(std::stoi(require_next())); }
            else if (arg == "--phonemes") { show_phonemes = true; }
            else if (arg == "--json-meta") { json_meta = true; }
            else if (arg == "--rate") { config.speech_rate = parse_float(require_next(), arg); }
            else if (arg == "--pitch") { config.fundamental_hz = parse_float(require_next(), arg); }
            else if (arg == "--tract") { config.vocal_tract_length_m = parse_float(require_next(), arg); }
            else if (arg == "--robotic") { config.roboticity = parse_float(require_next(), arg); }
            else if (arg == "--articulation") { config.articulation = parse_float(require_next(), arg); }
            else if (arg == "--breath") { config.breathiness = parse_float(require_next(), arg); }
            else if (arg == "--nasality") { config.nasality = parse_float(require_next(), arg); }
            else if (arg == "--intonation") { config.intonation_depth = parse_float(require_next(), arg); }
            else if (arg == "--temp") { config.air.temperature_celsius = parse_float(require_next(), arg); }
            else if (arg == "--pressure") { config.air.pressure_pascals = parse_float(require_next(), arg); }
            else if (arg == "--oxygen") { config.air.oxygen_fraction = parse_float(require_next(), arg); }
            else if (arg == "--helium") { config.air.helium_fraction = parse_float(require_next(), arg); }
            else if (arg == "--humidity") { config.air.relative_humidity = parse_float(require_next(), arg); }
            else if (arg == "--gravity") { config.air.gravity_m_s2 = parse_float(require_next(), arg); }
            else if (arg == "--wind") { config.air.ambient_wind_m_s = parse_float(require_next(), arg); }
            else if (arg == "--reverb") { config.air.room_reverb = parse_float(require_next(), arg); }
            else { throw std::invalid_argument("Unknown flag: " + arg); }
        }

        if (use_stdin) {
            text.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
        }
        if (text.empty()) {
            std::cerr << "ABEL: Provide text with --say or --stdin.\n";
            return 2;
        }

        const abel::SpeechSynthesizer synth(config);
        const abel::SynthesisOutput res = synth.synthesize_detailed(text);
        if (res.audio.empty()) {
            std::cerr << "ABEL: No speakable phonemes were generated.\n";
            return 2;
        }
        synth.write_wav(output_path, res.audio, bit_depth);

        const abel::AirState& a = res.air_state;
        if (json_meta) {
            std::cout << std::fixed << std::setprecision(4)
                      << "{\"output\":\"" << output_path << "\","
                      << "\"duration_s\":" << res.duration_seconds << ","
                      << "\"density_kg_m3\":" << a.density_kg_m3 << ","
                      << "\"sound_speed_m_s\":" << a.sound_speed_m_s << ","
                      << "\"acoustic_impedance\":" << a.acoustic_impedance << ","
                      << "\"reynolds\":" << a.reynolds_number << ","
                      << "\"subglottal_pa\":" << a.subglottal_pressure_pa << ","
                      << "\"airflow_m_s\":" << a.airflow_velocity_m_s << ","
                      << "\"tract_scale\":" << a.tract_scale_factor << "}\n";
        } else {
            std::cout << "Wrote " << output_path << " (" << res.duration_seconds << " s, "
                      << config.sample_rate << " Hz " << bit_depth << "-bit mono PCM)\n"
                      << "rho=" << a.density_kg_m3 << " kg/m^3 | c=" << a.sound_speed_m_s
                      << " m/s | Z=" << a.acoustic_impedance << " Pa*s/m | Re=" << a.reynolds_number
                      << " | airflow=" << a.airflow_velocity_m_s << " m/s\n";
        }

        if (show_phonemes) {
            for (const auto& p : res.phonemes) {
                std::cout << "  " << std::setw(6) << p.symbol
                          << " [" << abel::SpeechSynthesizer::kind_name(p.kind) << "] "
                          << std::fixed << std::setprecision(3)
                          << p.start_seconds << "s.." << p.end_seconds << "s "
                          << p.word << "\n";
            }
        }
        return 0;
    } catch (const std::exception& err) {
        std::cerr << "ABEL error: " << err.what() << '\n';
        return 1;
    }
}
