#include "sfz.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <map>
#include <utility>

namespace anachronaut {
namespace {

using Values = std::map<std::string, std::string>;
constexpr std::uint64_t max_sfz_bytes = 16ull * 1024ull * 1024ull;
constexpr std::uint64_t max_expanded_sfz_bytes = 64ull * 1024ull * 1024ull;
constexpr unsigned max_include_depth = 32;
constexpr std::size_t max_round_robin_groups = 64;

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

std::string trim(const std::string& value) {
    std::size_t first = 0;
    while (first < value.size() && std::isspace(static_cast<unsigned char>(value[first])) != 0)
        ++first;
    std::size_t last = value.size();
    while (last > first && std::isspace(static_cast<unsigned char>(value[last - 1])) != 0)
        --last;
    return value.substr(first, last - first);
}

std::vector<std::string> split_header_fragments(const std::string& line) {
    std::vector<std::string> fragments;
    std::size_t start = 0;
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"')
            quoted = !quoted;
        if (!quoted && c == '/' && i + 1 < line.size() && line[i + 1] == '/')
            break;
        if (!quoted && c == '<') {
            if (i > start)
                fragments.push_back(line.substr(start, i - start));
            start = i;
        }
    }
    if (start < line.size())
        fragments.push_back(line.substr(start));
    return fragments;
}

bool comment_at(const std::string& text, std::size_t position) noexcept {
    return position + 1 < text.size() && text[position] == '/' && text[position + 1] == '/';
}

bool assignment_at(const std::string& text, std::size_t position) noexcept {
    if (position >= text.size() || std::isspace(static_cast<unsigned char>(text[position])) != 0)
        return false;
    const std::size_t equals = text.find('=', position);
    if (equals == std::string::npos || equals == position)
        return false;
    for (std::size_t i = position; i < equals; ++i) {
        if (std::isspace(static_cast<unsigned char>(text[i])) != 0 || comment_at(text, i))
            return false;
    }
    return true;
}

void parse_assignments(const std::string& text, Values& values) {
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor])) != 0)
            ++cursor;
        if (cursor >= text.size() || comment_at(text, cursor))
            break;
        if (!assignment_at(text, cursor)) {
            while (cursor < text.size() &&
                   std::isspace(static_cast<unsigned char>(text[cursor])) == 0 &&
                   !comment_at(text, cursor))
                ++cursor;
            continue;
        }

        const std::size_t equals = text.find('=', cursor);
        const std::string key = lower(text.substr(cursor, equals - cursor));
        std::size_t value_begin = equals + 1;
        while (value_begin < text.size() &&
               (text[value_begin] == ' ' || text[value_begin] == '\t'))
            ++value_begin;
        std::size_t value_end = value_begin;
        std::size_t next_cursor = value_begin;
        const bool quoted = value_begin < text.size() && text[value_begin] == '"';
        if (quoted) {
            ++value_begin;
            value_end = value_begin;
            while (value_end < text.size() && text[value_end] != '"')
                ++value_end;
            next_cursor = value_end < text.size() ? value_end + 1 : value_end;
        } else if (key == "sample" || key == "default_path") {
            while (value_end < text.size() && !comment_at(text, value_end)) {
                if (std::isspace(static_cast<unsigned char>(text[value_end])) != 0) {
                    std::size_t next = value_end;
                    while (next < text.size() &&
                           std::isspace(static_cast<unsigned char>(text[next])) != 0)
                        ++next;
                    if (next >= text.size() || comment_at(text, next) || assignment_at(text, next))
                        break;
                    value_end = next;
                } else {
                    ++value_end;
                }
            }
            next_cursor = value_end;
        } else {
            while (value_end < text.size() &&
                   std::isspace(static_cast<unsigned char>(text[value_end])) == 0 &&
                   !comment_at(text, value_end))
                ++value_end;
            next_cursor = value_end;
        }

        const std::string value = trim(text.substr(value_begin, value_end - value_begin));
        if (!key.empty() && !value.empty()) {
            values[key] = value;
            if (key == "key") {
                values["lokey"] = value;
                values["hikey"] = value;
                values["pitch_keycenter"] = value;
            }
        }
        cursor = next_cursor;
    }
}

const std::string* find_value(const Values& values,
                              std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        const auto it = values.find(key);
        if (it != values.end())
            return &it->second;
    }
    return nullptr;
}

bool parse_double(const std::string& text, double& value) {
    const std::string cleaned = trim(text);
    if (cleaned.empty())
        return false;
    char* end = nullptr;
    errno = 0;
    value = std::strtod(cleaned.c_str(), &end);
    return end != cleaned.c_str() && end != nullptr && *end == '\0' && errno != ERANGE &&
        std::isfinite(value);
}

bool parse_integer(const std::string& text, int& value) {
    const std::string cleaned = trim(text);
    if (cleaned.empty())
        return false;
    char* end = nullptr;
    errno = 0;
    const long parsed = std::strtol(cleaned.c_str(), &end, 10);
    if (end == cleaned.c_str() || end == nullptr || *end != '\0' || errno == ERANGE ||
        parsed < std::numeric_limits<int>::min() || parsed > std::numeric_limits<int>::max())
        return false;
    value = static_cast<int>(parsed);
    return true;
}

double number_value(const Values& values, std::initializer_list<const char*> keys,
                    double fallback, double minimum, double maximum,
                    std::vector<std::string>& warnings) {
    const std::string* text = find_value(values, keys);
    if (text == nullptr)
        return fallback;
    double value = 0.0;
    if (!parse_double(*text, value)) {
        warnings.push_back("Ungültiger Zahlenwert für " + std::string(*keys.begin()) + ": " + *text);
        return fallback;
    }
    return std::clamp(value, minimum, maximum);
}

int integer_value(const Values& values, std::initializer_list<const char*> keys,
                  int fallback, int minimum, int maximum,
                  std::vector<std::string>& warnings) {
    const std::string* text = find_value(values, keys);
    if (text == nullptr)
        return fallback;
    int value = 0;
    if (!parse_integer(*text, value)) {
        warnings.push_back("Ungültiger Ganzzahlwert für " + std::string(*keys.begin()) + ": " + *text);
        return fallback;
    }
    return std::clamp(value, minimum, maximum);
}

int note_value(const std::string& text, bool& ok) {
    const std::string cleaned = lower(trim(text));
    int numeric = 0;
    if (parse_integer(cleaned, numeric)) {
        ok = numeric >= 0 && numeric <= 127;
        return numeric;
    }
    if (cleaned.size() < 2 || cleaned.size() > 4) {
        ok = false;
        return 0;
    }
    int pitch = 0;
    switch (cleaned[0]) {
        case 'c': pitch = 0; break;
        case 'd': pitch = 2; break;
        case 'e': pitch = 4; break;
        case 'f': pitch = 5; break;
        case 'g': pitch = 7; break;
        case 'a': pitch = 9; break;
        case 'b': pitch = 11; break;
        default: ok = false; return 0;
    }
    std::size_t cursor = 1;
    if (cursor < cleaned.size() && cleaned[cursor] == '#') {
        ++pitch;
        ++cursor;
    } else if (cursor < cleaned.size() && cleaned[cursor] == 'b') {
        --pitch;
        ++cursor;
    }
    if (cursor >= cleaned.size()) {
        ok = false;
        return 0;
    }
    int octave = 0;
    if (!parse_integer(cleaned.substr(cursor), octave)) {
        ok = false;
        return 0;
    }
    const int note = (octave + 1) * 12 + pitch;
    ok = note >= 0 && note <= 127;
    return note;
}

int note_option(const Values& values, const char* key, int fallback,
                std::vector<std::string>& warnings) {
    const auto it = values.find(key);
    if (it == values.end())
        return fallback;
    bool ok = false;
    const int note = note_value(it->second, ok);
    if (!ok) {
        warnings.push_back("Ungültige Notenangabe für " + std::string(key) + ": " + it->second);
        return fallback;
    }
    return note;
}

std::filesystem::path sample_path(const std::string& value) {
    std::string normalized = value;
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    return std::filesystem::u8path(normalized);
}

void merge_values(Values& destination, const Values& source) {
    for (const auto& item : source)
        destination[item.first] = item.second;
}

std::string read_text_file(const std::filesystem::path& path, std::string& error) {
    std::error_code ecosystem;
    const auto size = std::filesystem::file_size(path, ecosystem);
    if (ecosystem || size > max_sfz_bytes) {
        error = "SFZ-Datei ist nicht lesbar oder zu groß: " + path.u8string();
        return {};
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = "SFZ-Datei konnte nicht geöffnet werden: " + path.u8string();
        return {};
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    input.read(text.data(), static_cast<std::streamsize>(text.size()));
    if (!input || static_cast<std::size_t>(input.gcount()) != text.size()) {
        error = "SFZ-Datei konnte nicht vollständig gelesen werden: " + path.u8string();
        return {};
    }
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xef &&
        static_cast<unsigned char>(text[1]) == 0xbb && static_cast<unsigned char>(text[2]) == 0xbf)
        text.erase(0, 3);
    return text;
}

std::filesystem::path absolute_normal_path(const std::filesystem::path& path) {
    std::error_code ecosystem;
    const auto absolute = std::filesystem::absolute(path, ecosystem);
    return (ecosystem ? path : absolute).lexically_normal();
}

bool parse_include_at(const std::string& text, std::size_t position,
                      std::string& include_name, std::size_t& end_position) {
    if (position + 8 > text.size() || text.compare(position, 8, "#include") != 0)
        return false;
    if (position > 0 && std::isspace(static_cast<unsigned char>(text[position - 1])) == 0 &&
        text[position - 1] != '>')
        return false;
    std::size_t cursor = position + 8;
    if (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor])) == 0 &&
        text[cursor] != '"')
        return false;
    while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor])) != 0)
        ++cursor;
    if (cursor >= text.size())
        return false;
    if (text[cursor] == '"') {
        const std::size_t end = text.find('"', cursor + 1);
        if (end == std::string::npos)
            return false;
        include_name = text.substr(cursor + 1, end - cursor - 1);
        end_position = end + 1;
    } else {
        const std::size_t end = text.find_first_of(" \t\r\n", cursor);
        include_name = text.substr(cursor, end == std::string::npos ? std::string::npos : end - cursor);
        end_position = end;
    }
    return !include_name.empty();
}

bool expand_sfz_includes(const std::filesystem::path& file_path,
                         const std::filesystem::path& root_directory,
                         std::vector<std::filesystem::path>& stack,
                         std::string& output,
                         std::vector<std::string>& warnings,
                         std::string& error,
                         std::uint64_t& expanded_bytes,
                         unsigned depth) {
    if (depth >= max_include_depth) {
        error = "Zu viele verschachtelte #include-Dateien (Maximum: 32)";
        return false;
    }
    const std::filesystem::path absolute_file = absolute_normal_path(file_path);
    if (std::find(stack.begin(), stack.end(), absolute_file) != stack.end()) {
        error = "Zyklisches #include erkannt: " + absolute_file.u8string();
        return false;
    }

    std::string read_error;
    const std::string text = read_text_file(absolute_file, read_error);
    if (!read_error.empty()) {
        if (depth == 0) {
            error = read_error;
            return false;
        }
        warnings.push_back(read_error);
        return true;
    }
    if (text.size() > max_expanded_sfz_bytes - expanded_bytes) {
        error = "Die expandierte SFZ-Datei überschreitet das Limit von 64 MiB";
        return false;
    }
    expanded_bytes += text.size();
    stack.push_back(absolute_file);
    struct StackGuard {
        std::vector<std::filesystem::path>& entries;
        ~StackGuard() { entries.pop_back(); }
    } guard{stack};

    std::size_t cursor = 0;
    bool quoted = false;
    while (cursor < text.size()) {
        if (!quoted && comment_at(text, cursor)) {
            const std::size_t line_end = text.find('\n', cursor);
            const std::size_t end = line_end == std::string::npos ? text.size() : line_end + 1;
            output.append(text, cursor, end - cursor);
            cursor = end;
        } else {
            if (text[cursor] == '"')
                quoted = !quoted;
            std::string include_name;
            std::size_t include_end = cursor;
            if (!quoted && parse_include_at(text, cursor, include_name, include_end)) {
                std::filesystem::path include_path = sample_path(include_name);
                if (include_path.is_relative())
                    include_path = root_directory / include_path;
                std::vector<std::filesystem::path> candidates{include_path};
                if (include_path.has_root_directory() && !include_path.has_root_name())
                    candidates.push_back(root_directory / include_path.relative_path());

                bool found = false;
                for (const auto& candidate : candidates) {
                    std::error_code ecosystem;
                    const bool exists = std::filesystem::exists(candidate, ecosystem);
                    if (ecosystem || !exists)
                        continue;
                    found = true;
                    if (!expand_sfz_includes(candidate, root_directory, stack, output, warnings,
                            error, expanded_bytes, depth + 1))
                        return false;
                    break;
                }
                if (!found)
                    warnings.push_back("Include-Datei wurde nicht gefunden: " + include_path.u8string());
                cursor = include_end == std::string::npos ? text.size() : include_end;
            } else {
                output.push_back(text[cursor]);
                ++cursor;
            }
        }
        if (output.size() > max_expanded_sfz_bytes) {
            error = "Die expandierte SFZ-Datei überschreitet das Limit von 64 MiB";
            return false;
        }
    }
    return true;
}

}

double Region::gain() const noexcept {
    return std::pow(10.0, volume_db / 20.0);
}

LoadResult load_sfz(const std::filesystem::path& path) {
    LoadResult result;
    try {
        std::string error;
        const std::filesystem::path absolute_file = absolute_normal_path(path);
        const std::filesystem::path base_directory = absolute_file.parent_path();
        std::vector<std::filesystem::path> include_stack;
        std::vector<std::string> include_warnings;
        std::uint64_t expanded_bytes = 0;
        std::string text;
        if (!expand_sfz_includes(absolute_file, base_directory, include_stack, text,
                include_warnings, error, expanded_bytes, 0)) {
            result.error = error;
            return result;
        }

        auto instrument = std::make_shared<Instrument>();
        instrument->source_path = path.u8string();
        instrument->name = path.stem().u8string();
        instrument->warnings = std::move(include_warnings);
        std::map<std::string, std::shared_ptr<const Sample>> sample_cache;
        Values global_values;
        Values master_values;
        Values group_values;
        Values control_values;
        Values region_values;
        Values* active_values = nullptr;
        bool in_region = false;

        auto finish_region = [&]() {
            if (!in_region)
                return;
            in_region = false;
            const std::string* sample_value = find_value(region_values, {"sample"});
            if (sample_value == nullptr) {
                instrument->warnings.push_back("Region ohne sample= wurde übersprungen");
                region_values.clear();
                return;
            }
            if (!sample_value->empty() && (*sample_value)[0] == '*') {
                instrument->warnings.push_back("Generierte SFZ-Samples werden nicht unterstützt: " +
                    *sample_value);
                region_values.clear();
                return;
            }

            const std::filesystem::path sample_name = sample_path(*sample_value);
            const std::string* default_path = find_value(region_values, {"default_path"});
            if (default_path == nullptr)
                default_path = find_value(control_values, {"default_path"});
            std::filesystem::path resolved = sample_name;
            if (resolved.is_relative()) {
                if (default_path != nullptr)
                    resolved = sample_path(*default_path) / resolved;
                resolved = base_directory / resolved;
            }
            std::vector<std::filesystem::path> candidates;
            auto add_candidate = [&](std::filesystem::path candidate) {
                candidate = candidate.lexically_normal();
                if (std::find(candidates.begin(), candidates.end(), candidate) == candidates.end())
                    candidates.push_back(std::move(candidate));
            };
            add_candidate(resolved);
            if (sample_name.has_root_directory() && !sample_name.has_root_name()) {
                if (default_path != nullptr)
                    add_candidate(base_directory / sample_path(*default_path) / sample_name.relative_path());
                add_candidate(base_directory / sample_name.relative_path());
            }

            std::shared_ptr<const Sample> loaded_sample;
            std::string wav_error;
            for (const auto& candidate : candidates) {
                const std::string cache_key = candidate.u8string();
                const auto sample_it = sample_cache.find(cache_key);
                if (sample_it != sample_cache.end()) {
                    loaded_sample = sample_it->second;
                    break;
                }
                std::string candidate_error;
                auto sample = load_wav_sample(candidate, candidate_error);
                if (sample != nullptr) {
                    loaded_sample = sample;
                    sample_cache.emplace(cache_key, std::move(sample));
                    break;
                }
                wav_error = std::move(candidate_error);
            }
            if (loaded_sample == nullptr) {
                instrument->warnings.push_back(wav_error);
                region_values.clear();
                return;
            }

            Region region;
            region.sample = std::move(loaded_sample);
            if (const auto it = region_values.find("key"); it != region_values.end()) {
                bool ok = false;
                const int key = note_value(it->second, ok);
                if (ok) {
                    region.lo_key = key;
                    region.hi_key = key;
                    region.key_center = key;
                } else {
                    instrument->warnings.push_back("Ungültige key-Angabe: " + it->second);
                }
            }
            region.lo_key = note_option(region_values, "lokey", region.lo_key, instrument->warnings);
            region.hi_key = note_option(region_values, "hikey", region.hi_key, instrument->warnings);
            region.key_center = note_option(region_values, "pitch_keycenter", region.key_center,
                instrument->warnings);
            region.lo_velocity = integer_value(region_values, {"lovel", "lo_vel"}, 0, 0, 127,
                instrument->warnings);
            region.hi_velocity = integer_value(region_values, {"hivel", "hi_vel"}, 127, 0, 127,
                instrument->warnings);
            if (region.lo_key > region.hi_key)
                std::swap(region.lo_key, region.hi_key);
            if (region.lo_velocity > region.hi_velocity)
                std::swap(region.lo_velocity, region.hi_velocity);
            region.transpose = integer_value(region_values, {"transpose"}, 0, -127, 127,
                instrument->warnings);
            region.tune_cents = number_value(region_values, {"tune"}, 0.0, -1200.0, 1200.0,
                instrument->warnings);
            region.volume_db = number_value(region_values, {"volume"}, 0.0, -96.0, 48.0,
                instrument->warnings);
            region.attack_seconds = number_value(region_values, {"ampeg_attack"}, 0.0, 0.0, 120.0,
                instrument->warnings);
            region.release_seconds = number_value(region_values, {"ampeg_release"}, 0.0, 0.0, 120.0,
                instrument->warnings);

            const std::string* loop_mode = find_value(region_values, {"loop_mode", "loopmode"});
            if (loop_mode != nullptr) {
                const std::string mode = lower(trim(*loop_mode));
                if (mode == "one_shot")
                    region.loop_mode = LoopMode::one_shot;
                else if (mode == "loop_continuous")
                    region.loop_mode = LoopMode::loop_continuous;
                else if (mode == "loop_sustain")
                    region.loop_mode = LoopMode::loop_sustain;
                else if (mode == "no_loop")
                    region.loop_mode = LoopMode::no_loop;
                else
                    instrument->warnings.push_back("Unbekannter loop_mode: " + *loop_mode);
            }
            const std::size_t frames = region.sample->frames();
            const int default_loop_start = region.sample->has_embedded_loop
                ? static_cast<int>(region.sample->embedded_loop_start) : 0;
            const int loop_start = integer_value(region_values, {"loop_start", "loopstart"},
                default_loop_start, 0, static_cast<int>(frames - 1), instrument->warnings);
            region.loop_start = static_cast<std::size_t>(loop_start);
            region.loop_end = region.sample->has_embedded_loop
                ? region.sample->embedded_loop_end_exclusive : frames;
            if (find_value(region_values, {"loop_end", "loopend"}) != nullptr) {
                const int loop_end = integer_value(region_values, {"loop_end", "loopend"},
                    static_cast<int>(frames - 1), 0, static_cast<int>(frames - 1),
                    instrument->warnings);
                region.loop_end = static_cast<std::size_t>(loop_end) + 1;
            }
            if (loop_mode == nullptr && region.sample->has_embedded_loop)
                region.loop_mode = LoopMode::loop_continuous;
            if (region.loop_end <= region.loop_start &&
                (region.loop_mode == LoopMode::loop_continuous ||
                 region.loop_mode == LoopMode::loop_sustain)) {
                instrument->warnings.push_back("Ungültige Loop-Grenzen; Loop wurde deaktiviert");
                region.loop_mode = LoopMode::no_loop;
            }

            region.round_robin_length = integer_value(region_values, {"seq_length"}, 0, 0, 1000,
                instrument->warnings);
            region.round_robin_position = integer_value(region_values, {"seq_position"}, 1, 0, 1000,
                instrument->warnings);
            if (region.round_robin_length > 1 && region.round_robin_position == 0) {
                instrument->warnings.push_back("Region mit seq_position=0 wurde übersprungen");
                region_values.clear();
                return;
            }
            if (region.round_robin_position > region.round_robin_length &&
                region.round_robin_length > 0) {
                instrument->warnings.push_back("seq_position größer als seq_length; Region übersprungen");
                region_values.clear();
                return;
            }
            instrument->regions.push_back(std::move(region));
            region_values.clear();
        };

        std::size_t line_start = 0;
        while (line_start <= text.size()) {
            const std::size_t line_end = text.find('\n', line_start);
            const std::string line = text.substr(line_start,
                line_end == std::string::npos ? std::string::npos : line_end - line_start);
            for (const auto& fragment : split_header_fragments(line)) {
                const std::string cleaned = trim(fragment);
                if (cleaned.empty())
                    continue;
                if (cleaned.front() == '<') {
                    const std::size_t close = cleaned.find('>');
                    if (close != std::string::npos) {
                        const std::string header = lower(cleaned.substr(1, close - 1));
                        finish_region();
                        active_values = nullptr;
                        if (header == "region") {
                            region_values = global_values;
                            merge_values(region_values, master_values);
                            merge_values(region_values, group_values);
                            active_values = &region_values;
                            in_region = true;
                        } else if (header == "global") {
                            global_values.clear();
                            master_values.clear();
                            group_values.clear();
                            active_values = &global_values;
                        } else if (header == "master") {
                            master_values.clear();
                            group_values.clear();
                            active_values = &master_values;
                        } else if (header == "group") {
                            group_values.clear();
                            active_values = &group_values;
                        } else if (header == "control") {
                            control_values.clear();
                            active_values = &control_values;
                        }
                        if (active_values != nullptr)
                            parse_assignments(cleaned.substr(close + 1), *active_values);
                    }
                } else if (active_values != nullptr) {
                    parse_assignments(cleaned, *active_values);
                }
            }
            if (line_end == std::string::npos)
                break;
            line_start = line_end + 1;
        }
        finish_region();

        std::map<std::string, int> round_robin_groups;
        for (auto& region : instrument->regions) {
            if (region.round_robin_length <= 1)
                continue;
            const std::string key = std::to_string(region.round_robin_length) + ":" +
                std::to_string(region.lo_key) + ":" + std::to_string(region.hi_key);
            auto it = round_robin_groups.find(key);
            if (it == round_robin_groups.end()) {
                const int index = static_cast<int>(round_robin_groups.size());
                it = round_robin_groups.emplace(key, index).first;
            }
            region.round_robin_group = it->second;
        }
        instrument->round_robin_groups = round_robin_groups.size();
        if (instrument->round_robin_groups > max_round_robin_groups) {
            result.error = "Zu viele unabhängige Round-Robin-Gruppen (Maximum: 64)";
            return result;
        }
        if (instrument->regions.empty()) {
            result.error = "Keine abspielbaren SFZ-Regionen gefunden";
            if (!instrument->warnings.empty())
                result.error += ": " + instrument->warnings.front();
            return result;
        }
        result.instrument = std::move(instrument);
        return result;
    } catch (const std::exception& exception) {
        result.error = std::string("SFZ konnte nicht geladen werden: ") + exception.what();
        return result;
    } catch (...) {
        result.error = "SFZ konnte wegen eines unbekannten Fehlers nicht geladen werden";
        return result;
    }
}

}
