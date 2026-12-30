// -*-c++-*-
/**
 * TuningsImpl.h
 * Copyright 2019-2020 Paul Walker
 * Released under the MIT License. See LICENSE.md
 *
 * This contains the nasty nitty gritty implementation of the api in Tunings.h. You probably
 * don't need to read it unless you have found and are fixing a bug, are curious, or want
 * to add a feature to the API. For usages of this library, the documentation in Tunings.h and
 * the usages in tests/all_tests.cpp should provide you more than enough guidance.
 */

#ifndef __INCLUDE_TUNINGS_IMPL_H
#define __INCLUDE_TUNINGS_IMPL_H

#include <iostream>
#include <iomanip>
#include <fstream>
#include <cstdlib>
#include <math.h>
#include <sstream>
#include <cctype>
#include <cmath>
#include <regex>
#include <numeric>
#include <limits>
#include <stdexcept>
#include <algorithm>
#include <optional>

namespace Tunings
{
// Thank you to: https://gist.github.com/josephwb/df09e3a71679461fc104
inline std::istream &getlineEndingIndependent(std::istream &is, std::string &t)
{
    t.clear();

    std::istream::sentry se(is, true);
    if (!se)
        return is;

    std::streambuf *sb = is.rdbuf();

    for (;;)
    {
        int c = sb->sbumpc();
        switch (c)
        {
        case '\n':
            return is;
        case '\r':
            if (sb->sgetc() == '\n')
            {
                sb->sbumpc();
            }
            return is;
        case EOF:
            is.setstate(std::ios::eofbit);
            if (t.empty())
            {
                is.setstate(std::ios::badbit);
            }
            return is;
        default:
            t += (char)c;
        }
    }
}

inline double locale_atof(const char *s)
{
    double result = 0;
    std::istringstream istr(s);
    istr.imbue(std::locale("C"));
    istr >> result;
    return result;
}

inline unsigned positive_mod(int v, unsigned m)
{
    int mod = v % (int)m;
    if (mod < 0)
        mod += m;
    return mod;
}

inline Tone toneFromString(const std::string &fullLine, int lineno)
{
    Tone t;
    t.stringRep = fullLine;
    t.lineno = lineno;

    // Allow end-of-line comments, e.g. "555/524 ! c# 138.75 Hz"
    std::string line = fullLine.substr(0, fullLine.find("!", 0));

    if (line.find('.') != std::string::npos)
    {
        t.type = Tone::kToneCents;
        t.cents = locale_atof(line.c_str());
    }
    else
    {
        t.type = Tone::kToneRatio;
        auto slashPos = line.find('/');
        if (slashPos == std::string::npos)
        {
            t.ratio_n = atoll(line.c_str());
            t.ratio_d = 1;
        }
        else
        {
            t.ratio_n = atoll(line.substr(0, slashPos).c_str());
            t.ratio_d = atoll(line.substr(slashPos + 1).c_str());
        }

        if (t.ratio_n == 0 || t.ratio_d == 0)
        {
            std::string s = "Invalid tone in SCL file.";
            if (lineno >= 0)
                s += "Line " + std::to_string(lineno) + ".";
            s += " Line is '" + line + "'.";
            throw TuningError(s);
        }
        // 2^(cents/1200) = n/d
        // cents = 1200 * log(n/d) / log(2)

        t.cents = 1200 * log(1.0 * t.ratio_n / t.ratio_d) / log(2.0);
    }
    t.floatValue = t.cents / 1200.0 + 1.0;
    return t;
}

inline Scale readSCLStream(std::istream &inf)
{
    std::string line;
    const int read_header = 0, read_count = 1, read_note = 2, trailing = 3;
    int state = read_header;

    Scale res;
    std::ostringstream rawOSS;
    int lineno = 0;
    bool declaredNameSet = false;

    while (getlineEndingIndependent(inf, line))
    {
        rawOSS << line << "\n";
        lineno++;

        if (!declaredNameSet && !line.empty() && line[0] == '!')
        {
            std::string_view nameCandidate(line);
            nameCandidate.remove_prefix(1);

            while (!nameCandidate.empty() &&
                   (nameCandidate.front() == ' ' || nameCandidate.front() == '\t'))
            {
                nameCandidate.remove_prefix(1);
            }

            while (!nameCandidate.empty() &&
                   (nameCandidate.back() == ' ' || nameCandidate.back() == '\t'))
            {
                nameCandidate.remove_suffix(1);
            }

            // an ASCL directive is not a name
            if (!nameCandidate.empty() && !nameCandidate.starts_with("@ABL"))
            {
                res.name = std::string(nameCandidate);
            }

            declaredNameSet = true;
            res.comments.push_back(line);
            continue;
        }

        if ((state == read_note && line.empty()) || line[0] == '!')
        {
            res.comments.push_back(line);
            continue;
        }
        switch (state)
        {
        case read_header:
            res.description = line;
            state = read_count;
            break;
        case read_count:
            res.count = atoi(line.c_str());
            if (res.count < 1)
            {
                throw TuningError("Invalid SCL note count.");
            }
            state = read_note;
            break;
        case read_note:
            auto t = toneFromString(line, lineno);
            res.tones.push_back(t);
            if ((int)res.tones.size() == res.count)
                state = trailing;

            break;
        }
    }

    if (!(state == read_note || state == trailing))
    {
        std::ostringstream oss;
        oss << "Incomplete SCL content. Only able to read " << lineno
            << " lines of data. Found content up to ";
        switch (state)
        {
        case read_header:
            oss << "reading header.";
            break;
        case read_count:
            oss << "reading scale count.";
            break;
        default:
            oss << "unknown state.";
            break;
        }
        throw TuningError(oss.str());
    }

    if ((int)res.tones.size() != res.count)
    {
        std::string s =
            "Read fewer notes than count in file. Count = " + std::to_string(res.count) +
            " notes. Array size = " + std::to_string(res.tones.size());
        throw TuningError(s);
    }
    res.rawText = rawOSS.str();
    return res;
}

inline Scale readSCLFile(const std::string &path) { return readSCLFile<std::string>(path); }

inline Scale readSCLFile(const char *path) { return readSCLFile<std::string>(std::string(path)); }

inline Scale readSCLFile(const StreamablePath auto &path)
{
    using P = std::remove_cvref_t<decltype(path)>;

    auto inf = std::ifstream(path);

    if (!inf)
    {
        std::string errMsg = "Unable to open file '";

        if constexpr (PathWithU8<P>)
        {
#if defined(__cpp_char8_t)
            const auto &s = path.u8string();
            errMsg.append(reinterpret_cast<const char *>(s.data()), s.size());
#else
            errMsg += path.u8string();
#endif
        }
        else
        {
            errMsg += std::string(path);
        }

        errMsg += "'";
        throw TuningError(errMsg);
    }

    auto res = readSCLStream(inf);

    if (res.name.empty())
    {
        if constexpr (PathWithStemU8<P>)
        {
#if defined(__cpp_char8_t)
            const auto &s = path.filename().stem().u8string();
            res.name.assign(reinterpret_cast<const char *>(s.data()), s.size());
#else
            res.name = path.filename().stem().u8string();
#endif
        }
        else
        {
            std::string s(path);
            auto sep = s.find_last_of("/\\");
            if (sep != std::string::npos)
                s = s.substr(sep + 1);
            auto dot = s.find_last_of('.');
            res.name = (dot == std::string::npos) ? s : s.substr(0, dot);
        }
    }

    return res;
}

inline Scale parseSCLData(const std::string &d)
{
    std::istringstream iss(d);
    auto res = readSCLStream(iss);
    res.name = "Scale from patch";
    return res;
}

inline Scale evenTemperament12NoteScale()
{
    std::string data = R"SCL(! 12 Tone Equal Temperament.scl
!
12 Tone Equal Temperament | ED2-12 - Equal division of harmonic 2 into 12 parts
 12
!
 100.00000
 200.00000
 300.00000
 400.00000
 500.00000
 600.00000
 700.00000
 800.00000
 900.00000
 1000.00000
 1100.00000
 2/1
)SCL";
    return parseSCLData(data);
}

inline Scale evenDivisionOfSpanByM(int Span, int M)
{
    if (Span <= 0)
        throw Tunings::TuningError("Span should be a positive number. You entered " +
                                   std::to_string(Span));
    if (M <= 0)
        throw Tunings::TuningError(
            "You must divide the period into at least one step. You entered " + std::to_string(M));

    std::ostringstream oss;
    oss.imbue(std::locale("C"));
    oss << "! Automatically generated ED" << Span << "-" << M << " scale\n";
    oss << "Automatically generated ED" << Span << "-" << M << " scale\n";
    oss << M << "\n";
    oss << "!\n";

    double topCents = 1200.0 * log(1.0 * Span) / log(2.0);
    double dCents = topCents / M;
    for (int i = 1; i < M; ++i)
        oss << std::fixed << dCents * i << "\n";
    oss << Span << "/1\n";

    return parseSCLData(oss.str());
}

inline Scale evenDivisionOfCentsByM(float Cents, int M, const std::string &lastLabel)
{
    if (Cents <= 0)
        throw Tunings::TuningError("Cents should be a positive number. You entered " +
                                   std::to_string(Cents));
    if (M <= 0)
        throw Tunings::TuningError(
            "You must divide the period into at least one step. You entered " + std::to_string(M));

    std::ostringstream oss;
    oss.imbue(std::locale("C"));
    oss << "! Automatically generated Even Division of " << Cents << " ct into " << M << " scale\n";
    oss << "Automatically generated Even Division of " << Cents << " ct into " << M << " scale\n";
    oss << M << "\n";
    oss << "!\n";

    double topCents = Cents;
    double dCents = topCents / M;
    for (int i = 1; i < M; ++i)
        oss << std::fixed << dCents * i << "\n";
    if (lastLabel.empty())
        oss << Cents << "\n";
    else
        oss << lastLabel << "\n";

    return parseSCLData(oss.str());
}

inline KeyboardMapping readKBMStream(std::istream &inf)
{
    std::string line;

    KeyboardMapping res;
    std::ostringstream rawOSS;
    res.keys.clear();

    enum parsePosition
    {
        map_size = 0,
        first_midi,
        last_midi,
        middle,
        reference,
        freq,
        degree,
        keys,
        trailing
    };
    parsePosition state = map_size;

    // the tuning does int arithmetic on these, so keep file values well inside int
    constexpr int maxNote{1024};
    constexpr int maxMapSize{1024};
    // keeps the scale expansion's rotations * octave degree inside int
    constexpr int maxDegree{32768};

    int lineno = 0;
    while (getlineEndingIndependent(inf, line))
    {
        rawOSS << line << "\n";
        lineno++;
        if (line[0] == '!')
        {
            continue;
        }

        if (line == "x")
            line = "-1";
        else if (state != trailing)
        {
            const char *lc = line.c_str();
            bool validLine = line.length() > 0;
            char badChar = '\0';
            while (validLine && *lc != '\0')
            {
                if (!(*lc == ' ' || std::isdigit(*lc) || *lc == '.' || *lc == (char)13 ||
                      *lc == '\n'))
                {
                    validLine = false;
                    badChar = *lc;
                }
                lc++;
            }
            if (!validLine)
            {
                throw TuningError("Invalid line " + std::to_string(lineno) + ". line='" + line +
                                  "'. Bad character is '" + badChar + "/" +
                                  std::to_string((int)badChar) + "'");
            }
        }

        // atoi is undefined when the digits overflow int
        long long i = std::strtoll(line.c_str(), nullptr, 10);
        // overflow fails the read, leaving inf on libc++ but DBL_MAX on libstdc++
        double v = 0;
        std::istringstream vs(line);
        vs.imbue(std::locale("C"));
        bool vRead = static_cast<bool>(vs >> v);

        auto bounded = [&](const char *what, long long lo, long long hi) -> int
        {
            if (i < lo || i > hi)
                throw TuningError("Invalid " + std::string(what) + " on line " +
                                  std::to_string(lineno) + ". line='" + line +
                                  "'. It must be between " + std::to_string(lo) + " and " +
                                  std::to_string(hi) + ".");
            return (int)i;
        };

        switch (state)
        {
        case map_size:
            res.count = bounded("map size", 0, maxMapSize);
            break;
        case first_midi:
            res.firstMidi = bounded("first midi note", -maxNote, maxNote);
            break;
        case last_midi:
            res.lastMidi = bounded("last midi note", -maxNote, maxNote);
            break;
        case middle:
            res.middleNote = bounded("middle note", -maxNote, maxNote);
            break;
        case reference:
            res.tuningConstantNote = bounded("reference note", -maxNote, maxNote);
            break;
        case freq:
            if (!vRead || !(v > 0) || !std::isfinite(v))
                throw TuningError("Invalid reference frequency on line " + std::to_string(lineno) +
                                  ". line='" + line + "'. It must be a positive number.");
            res.tuningFrequency = v;
            res.tuningPitch = res.tuningFrequency / MIDI_0_FREQ;
            break;
        case degree:
            res.octaveDegrees = bounded("formal octave degree", 0, maxDegree);
            break;
        case keys:
            res.keys.push_back(bounded("mapping entry", -1, maxDegree));
            if ((int)res.keys.size() == res.count)
                state = trailing;
            break;
        case trailing:
            break;
        }
        if (!(state == keys || state == trailing))
            state = (parsePosition)(state + 1);
        if (state == keys && res.count == 0)
            state = trailing;
    }

    if (!(state == keys || state == trailing))
    {
        std::ostringstream oss;
        oss << "Incomplete KBM stream. Only able to read " << lineno << " lines. Read up to ";
        switch (state)
        {
        case map_size:
            oss << "map size.";
            break;
        case first_midi:
            oss << "first midi note.";
            break;
        case last_midi:
            oss << "last midi note.";
            break;
        case middle:
            oss << "scale zero note.";
            break;
        case reference:
            oss << "scale reference note.";
            break;
        case freq:
            oss << "scale reference frequency.";
            break;
        case degree:
            oss << "scale degree.";
            break;
        default:
            oss << "unknown state";
            break;
        }
        throw TuningError(oss.str());
    }

    if ((int)res.keys.size() != res.count)
    {
        throw TuningError("Different number of keys than mapping file indicates. Count is " +
                          std::to_string(res.count) + " and we parsed " +
                          std::to_string(res.keys.size()) + " keys.");
    }

    res.rawText = rawOSS.str();
    return res;
}

inline KeyboardMapping readKBMFile(const std::string &path)
{
    return readKBMFile<std::string>(path);
}

inline KeyboardMapping readKBMFile(const char *path)
{
    return readKBMFile<std::string>(std::string(path));
}

inline KeyboardMapping readKBMFile(const StreamablePath auto &path)
{
    using P = std::remove_cvref_t<decltype(path)>;

    auto inf = std::ifstream(path);

    if (!inf)
    {
        std::string errMsg = "Unable to open file '";

        if constexpr (PathWithU8<P>)
        {
#if defined(__cpp_char8_t)
            const auto &s = path.u8string();
            errMsg.append(reinterpret_cast<const char *>(s.data()), s.size());
#else
            errMsg += path.u8string();
#endif
        }
        else
        {
            errMsg += std::string(path);
        }

        errMsg += "'";
        throw TuningError(errMsg);
    }

    auto res = readKBMStream(inf);

    if (res.name.empty())
    {
        if constexpr (PathWithStemU8<P>)
        {
#if defined(__cpp_char8_t)
            const auto &s = path.filename().stem().u8string();
            res.name.assign(reinterpret_cast<const char *>(s.data()), s.size());
#else
            res.name = path.filename().stem().u8string();
#endif
        }
        else
        {
            std::string s(path);
            auto sep = s.find_last_of("/\\");
            if (sep != std::string::npos)
                s = s.substr(sep + 1);
            auto dot = s.find_last_of('.');
            res.name = (dot == std::string::npos) ? s : s.substr(0, dot);
        }
    }

    return res;
}

inline KeyboardMapping parseKBMData(const std::string &d)
{
    std::istringstream iss(d);
    auto res = readKBMStream(iss);
    res.name = "Mapping from patch";
    return res;
}

inline Tuning::Tuning() : Tuning(evenTemperament12NoteScale(), KeyboardMapping()) {}
inline Tuning::Tuning(const Scale &s) : Tuning(s, KeyboardMapping()) {}
inline Tuning::Tuning(const KeyboardMapping &k) : Tuning(evenTemperament12NoteScale(), k) {}
inline Tuning::Tuning(const AbletonScale &as) : Tuning(as.scale, as.keyboardMapping)
{
    this->notationMapping = as.notationMapping;
}

inline Tuning::Tuning(const Scale &s_, const KeyboardMapping &k_, bool allowTuningCenterOnUnmapped_)
    : allowTuningCenterOnUnmapped(allowTuningCenterOnUnmapped_)
{
    // Shadow on purpose to make sure we use the modified version from rotation - use for dev
    // int *scale{0}, keyboardMapping{0};
    this->scale = s_;
    this->keyboardMapping = k_;

    Scale s = s_;
    KeyboardMapping k = k_;
    int oSP = 0;
    if (s.count <= 0)
        throw TuningError("Unable to tune to a scale with no notes. Your scale provided " +
                          std::to_string(s.count) + " notes.");

    int useMiddleNote{k.middleNote};
    if (k.count > 0)
    {
        // These walk the mapping window one mapping at a time until it spans the
        // tuning note. Both bounds come from a .kbm file, so a file naming a
        // distant tuning constant note spins here for as many iterations as the
        // gap divided by the count - billions of them for a large value, with
        // useMiddleNote overflowing int along the way. In legitimate files these
        // notes are MIDI notes, so the widest real case is a single key mapping
        // walking the whole 0..127 range, which is 127 shifts. Stop well past that
        // and report it the way the rest of this constructor reports a mapping it
        // cannot use.
        constexpr int maxWindowShifts{1024};
        int shifts{0};

        auto tooFar = [&k]()
        {
            return TuningError(
                "Keyboard mapping cannot reach the tuning constant note. The mapping has " +
                std::to_string(k.count) + " keys starting at " + std::to_string(k.middleNote) +
                ", and the tuning constant note is " + std::to_string(k.tuningConstantNote) +
                ", which is too far away to map.");
        };

        // Is the KBM not spanning the tuning note
        auto mapStart = useMiddleNote;
        auto mapEnd = useMiddleNote + k.count;
        while (mapStart > k.tuningConstantNote)
        {
            if (++shifts > maxWindowShifts)
                throw tooFar();

            useMiddleNote -= k.count;
            mapStart = useMiddleNote;
            mapEnd = useMiddleNote + k.count;
        }
        while (mapEnd < k.tuningConstantNote)
        {
            if (++shifts > maxWindowShifts)
                throw tooFar();

            useMiddleNote += k.count;
            mapStart = useMiddleNote;
            mapEnd = useMiddleNote + k.count;
        }
    }

    int kbmRotations{1};
    for (const auto &kv : k.keys)
    {
        kbmRotations = std::max(kbmRotations, (int)std::ceil(1.0 * kv / s.count));
    }

    if (kbmRotations > 1)
    {
        // This means the KBM has mapped note 5 in a 4 note scale or some such
        // which implies an 'unwrap' operation. So what we are going to do is
        // create a new scale which is extended then update the kbm octave position
        // accordingly.
        Scale newS = s;
        newS.count = s.count * kbmRotations;
        auto backCents = s.tones.back().cents;
        auto pushOff = backCents;
        for (int i = 1; i < kbmRotations; ++i)
        {
            for (const auto &t : s.tones)
            {
                Tunings::Tone tCopy = t;
                tCopy.type = Tone::kToneCents;
                tCopy.cents += pushOff;
                tCopy.floatValue = tCopy.cents / 1200.0 + 1;

                newS.tones.push_back(tCopy);
            }
            pushOff += backCents;
        }
        s = newS;
        k.octaveDegrees *= kbmRotations;
        if (k.octaveDegrees == 0)
            k.octaveDegrees = s.count;
    }

    // From the KBM Spec: When not all scale degrees need to be mapped, the size of the map can be
    // smaller than the size of the scale.
    if (k.octaveDegrees > s.count)
    {
        throw TuningError("Unable to apply mapping of size " + std::to_string(k.octaveDegrees) +
                          " to smaller scale of size " + std::to_string(s.count));
    }

    // Scale expansion above changes what one repeat of the mapping means, and the Wrapped KBMs
    // tests pin how that path behaves, so it keeps the arithmetic it has always had below.
    const bool expandedScale = kbmRotations > 1;

    // A nonempty mapping with formal octave degree 0 also keeps its existing behaviour: it
    // repeats every mapping count, counted from the window moved to span the tuning note.
    const bool legacyWindow = expandedScale || (k.count > 0 && k.octaveDegrees == 0);

    // How many scale degrees one repeat of the keyboard mapping moves. Like Scala, that is the
    // formal octave degree of the KBM, not the size of the scale. A KBM with no formal octave
    // degree repeats every mapping count. See issue #68.
    const int mappingPeriod = k.octaveDegrees > 0 ? k.octaveDegrees : k.count;

    // Degrees count from the scale root key. The legacy paths count from the window moved
    // above to span the tuning note, as they always have.
    const int scaleRootNote = legacyWindow ? useMiddleNote : k.middleNote;

    // The scale degree a key plays, counted from the scale root, or nothing if it is unmapped
    auto degreeOfNote = [&](int note) -> std::optional<int>
    {
        int distance = note - scaleRootNote;
        if (k.count == 0)
            return distance;

        int mappingKey = (int)positive_mod(distance, k.count);
        int rotations = (distance - mappingKey) / k.count;
        int cm = k.keys[mappingKey];
        if (cm < 0)
            return std::nullopt;
        if (cm > s.count)
        {
            throw TuningError(
                std::string("Mapping KBM note longer than scale; key=" + std::to_string(cm) +
                            " scale count=" + std::to_string(s.count)));
        }

        if (expandedScale && k.octaveDegrees != k.count)
        {
            // Each repeat spans the whole expanded scale, and a 0 entry sits on the
            // formal octave of the repeat below
            return cm > 0 ? rotations * s.count + cm : (rotations - 1) * s.count + k.octaveDegrees;
        }
        return rotations * mappingPeriod + cm;
    };

    // Split a scale degree into whole scale periods and the tone index within one
    const double scalePeriod = s.tones[s.count - 1].floatValue - 1.0;
    auto splitDegree = [&s](int degree, int &rounds, int &thisRound)
    {
        rounds = (degree - 1) / s.count;
        thisRound = (degree - 1) % s.count;
        if (thisRound < 0)
        {
            thisRound += s.count;
            rounds -= 1;
        }
    };
    // The pitch of a scale degree above the scale root, in octaves
    auto pitchOfDegree = [&](int degree)
    {
        int rounds, thisRound;
        splitDegree(degree, rounds, thisRound);
        return s.tones[thisRound].floatValue - 1.0 + rounds * scalePeriod;
    };

    int posPitch0 = 256 + k.tuningConstantNote;
    double pitchMod = log(k.tuningPitch) / log(2) - 1;

    std::optional<int> tuningNoteDegree;
    if (legacyWindow)
    {
        // the mapping entry at the tuning note, without its repeat
        oSP = (int)positive_mod(k.tuningConstantNote - useMiddleNote, k.count);
        if (k.keys[oSP] >= 0)
            tuningNoteDegree = k.keys[oSP];
    }
    else
    {
        tuningNoteDegree = degreeOfNote(k.tuningConstantNote);
    }

    if (!tuningNoteDegree && !allowTuningCenterOnUnmapped)
    {
        oSP = (int)positive_mod(k.tuningConstantNote - k.middleNote, k.count);
        std::string message = "Keyboard mapping is tuning an unmapped key. ";
        message += "Your tuning mapping is mapping key " + std::to_string(k.tuningConstantNote) +
                   " as " + "the tuning constant note, but that is scale note " +
                   std::to_string(oSP) + " given your scale root of " +
                   std::to_string(k.middleNote) +
                   " which your mapping does not assign. Please set your tuning constant "
                   "note to a mapped key.";
        throw TuningError(message);
    }

    double tuningCenterPitchOffset;
    if (tuningNoteDegree)
    {
        tuningCenterPitchOffset = pitchOfDegree(*tuningNoteDegree);
    }
    else
    {
        // Tune halfway between the closest mapped keys either side, which may be in the
        // repeat below or above
        std::optional<int> low, high;
        for (int j = 1; j < k.count && !low; ++j)
            low = degreeOfNote(k.tuningConstantNote - j);
        for (int j = 1; j < k.count && !high; ++j)
            high = degreeOfNote(k.tuningConstantNote + j);

        if (!low || !high)
        {
            throw TuningError("Keyboard mapping is tuning an unmapped key, but no other key "
                              "of the mapping is mapped.");
        }
        tuningCenterPitchOffset = (pitchOfDegree(*low) + pitchOfDegree(*high)) / 2.0;
    }

    double pitches[N];

    for (int i = 0; i < N; ++i)
    {
        if (i == posPitch0)
        {
            pitches[i] = 1;
            scalepositiontable[i] =
                tuningNoteDegree ? (int)positive_mod(*tuningNoteDegree, s.count) : -1;
        }
        else
        {
            auto degree = degreeOfNote(i - 256);
            if (!degree)
            {
                pitches[i] = 0;
                scalepositiontable[i] = -1;
            }
            else
            {
                int rounds, thisRound;
                splitDegree(*degree, rounds, thisRound);
                pitches[i] =
                    s.tones[thisRound].floatValue + rounds * scalePeriod - tuningCenterPitchOffset;
                scalepositiontable[i] = (int)positive_mod(*degree, s.count);
            }
        }

        lptable[i] = pitches[i] + pitchMod;
        ptable[i] = pow(2.0, lptable[i]);

#if DEBUG_SCALES
        std::cout << "PITCH: i=" << i << " n=" << i - 256 << " p=" << pitches[i]
                  << " pos=" << scalepositiontable[i] << " tcpo=" << tuningCenterPitchOffset
                  << " fr=" << ptable[i] * 8.175798915 << std::endl;
#endif
    }

    /*
     * Finally we may have constructed an invalid tuning
     */
}

inline double Tuning::frequencyForMidiNote(int mn) const
{
    auto mni = std::min(std::max(0, mn + 256), N - 1);
    return ptable[mni] * MIDI_0_FREQ;
}

inline double Tuning::frequencyForMidiNoteScaledByMidi0(int mn) const
{
    auto mni = std::min(std::max(0, mn + 256), N - 1);
    return ptable[mni];
}

inline double Tuning::logScaledFrequencyForMidiNote(int mn) const
{
    auto mni = std::min(std::max(0, mn + 256), N - 1);
    return lptable[mni];
}

inline double Tuning::retuningFromEqualInCentsForMidiNote(int mn) const
{
    return retuningFromEqualInSemitonesForMidiNote(mn) * 100.0;
}
inline double Tuning::retuningFromEqualInSemitonesForMidiNote(int mn) const
{
    return logScaledFrequencyForMidiNote(mn) * 12 - mn;
}

inline int Tuning::scalePositionForMidiNote(int mn) const
{
    auto mni = std::min(std::max(0, mn + 256), N - 1);
    return scalepositiontable[mni];
}

inline bool Tuning::isMidiNoteMapped(int mn) const
{
    auto mni = std::min(std::max(0, mn + 256), N - 1);
    return scalepositiontable[mni] >= 0;
}

inline int Tuning::midiNoteForNoteName(std::string noteName, int octave) const
{
    const auto it = std::find(notationMapping.names.begin(), notationMapping.names.end(), noteName);
    if (it == notationMapping.names.end())
    {
        std::string s = "Invalid note name '" + noteName + "'";
        throw TuningError(s);
    }
    int scalePosition = positive_mod(static_cast<int>(it - notationMapping.names.begin() + 1),
                                     notationMapping.count);
    return std::min(
        std::max(0, scalePosition + keyboardMapping.middleNote +
                        keyboardMapping.octaveDegrees * (octave - keyboardMapping.tuningOctave)),
        N - 1);
}

inline std::string Tuning::noteNameForScalePosition(int scalePosition) const
{
    if (notationMapping.count == 0)
    {
        std::string s = "No note names found in the tuning.";
        throw TuningError(s);
    }
    return notationMapping.names.at(positive_mod(scalePosition - 1, notationMapping.count));
}

inline Tuning Tuning::withSkippedNotesInterpolated() const
{
    Tuning res = *this;
    for (int i = 1; i < N - 1; ++i)
    {
        if (scalepositiontable[i] < 0)
        {
            int nxt = i + 1;
            int prv = i - 1;
            while (prv >= 0 && scalepositiontable[prv] < 0)
                prv--;
            while (nxt < N && scalepositiontable[nxt] < 0)
                nxt++;

            // clamp to whichever neighbour exists
            if (prv < 0)
            {
                res.lptable[i] = lptable[nxt];
            }
            else if (nxt >= N)
            {
                res.lptable[i] = lptable[prv];
            }
            else
            {
                float dist = (float)(nxt - prv);
                float frac = (float)(i - prv) / dist;
                res.lptable[i] = (1.0 - frac) * lptable[prv] + frac * lptable[nxt];
            }
            res.ptable[i] = pow(2.0, res.lptable[i]);
        }
    }
    return res;
}

inline KeyboardMapping::KeyboardMapping()
    : count(0), firstMidi(0), lastMidi(127), middleNote(60), tuningConstantNote(60),
      tuningFrequency(MIDI_0_FREQ * 32.0), tuningPitch(32.0), tuningOctave(4), octaveDegrees(0),
      rawText(""), name("")
{
    std::ostringstream oss;
    oss.imbue(std::locale("C"));
    oss << "! Default KBM file\n";
    oss << count << "\n"
        << firstMidi << "\n"
        << lastMidi << "\n"
        << middleNote << "\n"
        << tuningConstantNote << "\n"
        << tuningFrequency << "\n"
        << octaveDegrees << "\n";
    rawText = oss.str();
}

inline KeyboardMapping tuneA69To(double freq) { return tuneNoteTo(69, freq); }

inline KeyboardMapping tuneNoteTo(int midiNote, double freq)
{
    return startScaleOnAndTuneNoteTo(60, midiNote, freq);
}

inline KeyboardMapping startScaleOnAndTuneNoteTo(int scaleStart, int midiNote, double freq)
{
    std::ostringstream oss;
    oss.imbue(std::locale("C"));
    oss << "! Automatically generated mapping, tuning note " << midiNote << " to " << freq
        << " Hz\n"
        << "!\n"
        << "! Size of map\n"
        << 0 << "\n"
        << "! First and last MIDI notes to map - map the entire keyboard\n"
        << 0 << "\n"
        << 127 << "\n"
        << "! Middle note where the first entry in the scale is mapped.\n"
        << scaleStart << "\n"
        << "! Reference note where frequency is fixed\n"
        << midiNote << "\n"
        << "! Frequency for MIDI note " << midiNote << "\n"
        << freq << "\n"
        << "! Scale degree for formal octave. This is an empty mapping, so:\n"
        << 0 << "\n"
        << "! Mapping. This is an empty mapping so list no keys\n";

    return parseKBMData(oss.str());
}

inline AbletonScale readASCLStream(std::istream &inf)
{
    AbletonScale as;

    /**
     * Reverse engineering Ableton Tuning web app to understand ASCL to KBM export.
     *
     * @see https://tuning.ableton.com/squigadooServer/squigadoo/modular-playground
     *
     * Start tracing at `scalaKbmFile`.
     */

    // Read the scale and create default KBM parameters
    as.scale = readSCLStream(inf);
    as.keyboardMapping.count = as.scale.count;
    as.keyboardMapping.firstMidi = 0;
    as.keyboardMapping.lastMidi = 127;
    as.keyboardMapping.middleNote = as.midiNoteForScalePosition(0);
    as.keyboardMapping.tuningConstantNote = as.midiNoteForScalePosition(0);
    as.keyboardMapping.octaveDegrees = as.keyboardMapping.count;
    as.keyboardMapping.keys = std::vector<int>(as.keyboardMapping.count);
    std::iota(as.keyboardMapping.keys.begin(), as.keyboardMapping.keys.end(), 0);

    // Parse the scale comments to detect @ABL extensions
    for (const auto &comment : as.scale.comments)
    {
        std::smatch command;
        if (!std::regex_match(comment, command, std::regex("!\\s+@ABL\\s+(.*?)\\s+(.*?)$")))
            continue;
        as.rawTexts.push_back(command[0]);
        if (command[1] == "NOTE_NAMES")
        {
            std::string rawText = command[2];
            std::smatch note_names;
            std::regex note_name_regex("\\s*(?:\"(.*?)\\s*\"|(\\S+))\\s*");
            std::string::const_iterator search_start(rawText.cbegin());
            while (std::regex_search(search_start, rawText.cend(), note_names, note_name_regex))
            {
                as.notationMapping.names.push_back(std::string(note_names[1]) +
                                                   std::string(note_names[2]));
                search_start = note_names.suffix().first;
            }

            // check the count before rotating; an empty list has no begin() + 1
            as.notationMapping.count = static_cast<int>(as.notationMapping.names.size());
            if (as.notationMapping.count != as.scale.count)
            {
                std::string s = "Invalid NOTE_NAMES entry '" + rawText + "': Expecting " +
                                std::to_string(as.scale.count) + " entries but received " +
                                std::to_string(as.notationMapping.count);
                throw TuningError(s);
            }

            // Move first note to last to correspond to scale.tones
            if (!as.notationMapping.names.empty())
            {
                std::rotate(as.notationMapping.names.begin(), as.notationMapping.names.begin() + 1,
                            as.notationMapping.names.end());
            }
        }
        else if (command[1] == "REFERENCE_PITCH")
        {
            std::string rp = command[2];
            std::smatch reference_pitch;
            if (std::regex_match(rp, reference_pitch,
                                 std::regex("\\s*(\\d+)\\s*(\\d+)\\s*([\\d.]+)\\s*$")))
            {
                // The regex only promises digits, not that they fit in an int, so a
                // long enough run of them makes stoi throw std::out_of_range. That
                // would leave this function by a route callers don't expect, since
                // everything else here reports a bad entry as a TuningError.
                try
                {
                    as.referencePitchOctave = std::stoi(reference_pitch[1]);
                    as.referencePitchIndex = std::stoi(reference_pitch[2]);
                }
                catch (const std::out_of_range &)
                {
                    throw TuningError("Invalid REFERENCE_PITCH entry '" + rp +
                                      "': octave or index is too large");
                }

                as.referencePitchFreq = locale_atof(reference_pitch.str(3).c_str());
                as.keyboardMapping.tuningFrequency = as.referencePitchFreq;
                as.keyboardMapping.tuningPitch = as.keyboardMapping.tuningFrequency / MIDI_0_FREQ;
                as.keyboardMapping.tuningConstantNote =
                    as.midiNoteForScalePosition(as.referencePitchIndex);
                as.keyboardMapping.tuningOctave = as.referencePitchOctave;
                as.keyboardMapping.middleNote = as.midiNoteForScalePosition(0);
            }
            else
            {
                std::string s = "Invalid REFERENCE_PITCH entry '" + rp + "'";
                throw TuningError(s);
            }
        }
        else if (command[1] == "NOTE_RANGE_BY_FREQUENCY")
        {
            // TODO
        }
        else if (command[1] == "NOTE_RANGE_BY_INDEX")
        {
            // TODO
        }
        else if (command[1] == "SOURCE")
        {
            as.source = command[2];
        }
        else if (command[1] == "LINK")
        {
            as.link = command[2];
        }
        else
        {
            std::string s = "Unhandled Ableton command '" + std::string(command[1]) + "'";
            throw TuningError(s);
        }
    }

    return as;
}

inline int AbletonScale::midiNoteForScalePosition(int scalePosition)
{
    auto middleFreq = MIDI_0_FREQ * (1 << 5);
    auto middleIndex = scalePositionForFrequency(middleFreq);
    return std::max(0, std::min(60 + (scalePosition - middleIndex), 127));
}

inline int AbletonScale::scalePositionForFrequency(double freq)
{
    // the walk below only terminates if the period ascends, so require that
    if (scale.tones.empty() || !std::isfinite(scale.tones.back().cents) ||
        scale.tones.back().cents <= 0)
    {
        std::string s = "Unable to locate a scale position for frequency " + std::to_string(freq) +
                        ": the scale's last tone must be a finite " +
                        "ascending interval, but it is ";
        s += scale.tones.empty() ? std::string("absent")
                                 : std::to_string(scale.tones.back().cents) + " cents";
        throw TuningError(s);
    }

    auto n = 0;
    auto r = frequencyForScalePosition(n);
    auto o = freq - r;
    auto i = o > 0 ? 1 : -1;
    auto s = std::abs(o);
    auto a = n;
    auto l = false;
    if (s <= std::numeric_limits<double>::epsilon())
        return n;

    // the walk moves one scale degree per step, so bound it by the scale
    const int maxSearchSteps = 128 * (int)scale.tones.size();
    int steps = 0;

    while (!l)
    {
        if (++steps > maxSearchSteps)
        {
            throw TuningError("Unable to locate a scale position for frequency " +
                              std::to_string(freq) + " after " + std::to_string(maxSearchSteps) +
                              " steps: the scale does not ascend towards it");
        }
        n += i;
        r = frequencyForScalePosition(n);
        o = std::abs(freq - r);
        if (o < s)
        {
            s = o;
            a = n;
        }
        if (i > 0)
            l = r > freq;
        else
            l = r < freq;
    }
    return a;
}

inline double AbletonScale::frequencyForScalePosition(int scalePosition)
{
    return referencePitchFreq * pow(2, (centsForScalePosition(scalePosition) -
                                        centsForScalePosition(referencePitchIndex)) /
                                           1200);
}

inline double AbletonScale::centsForScalePosition(int scalePosition)
{
    auto n = scale.tones.size();
    auto t = scale.tones[positive_mod(scalePosition, static_cast<unsigned>(n))];
    return t.cents + floor(1.0 * scalePosition / n) * scale.tones.back().cents;
}

inline AbletonScale readASCLFile(const std::string &fname)
{
    return readASCLFile<std::string>(fname);
}

inline AbletonScale readASCLFile(const char *fname)
{
    return readASCLFile<std::string>(std::string(fname));
}

inline AbletonScale readASCLFile(const StreamablePath auto &path)
{
    using P = std::remove_cvref_t<decltype(path)>;

    auto inf = std::ifstream(path);

    if (!inf)
    {
        std::string errMsg = "Unable to open file '";

        if constexpr (PathWithU8<P>)
        {
#if defined(__cpp_char8_t)
            const auto &s = path.u8string();
            errMsg.append(reinterpret_cast<const char *>(s.data()), s.size());
#else
            errMsg += path.u8string();
#endif
        }
        else
        {
            errMsg += std::string(path);
        }

        errMsg += "'";
        throw TuningError(errMsg);
    }

    auto res = readASCLStream(inf);

    if (res.scale.name.empty())
    {
        if constexpr (PathWithStemU8<P>)
        {
#if defined(__cpp_char8_t)
            const auto &s = path.filename().stem().u8string();
            res.scale.name.assign(reinterpret_cast<const char *>(s.data()), s.size());
#else
            res.scale.name = path.filename().stem().u8string();
#endif
        }
        else
        {
            std::string s(path);
            auto sep = s.find_last_of("/\\");
            if (sep != std::string::npos)
                s = s.substr(sep + 1);
            auto dot = s.find_last_of('.');
            res.scale.name = (dot == std::string::npos) ? s : s.substr(0, dot);
        }
    }

    return res;
}

inline AbletonScale parseASCLData(const std::string &d)
{
    std::istringstream iss(d);
    auto res = readASCLStream(iss);
    res.scale.name = "AbletonScale from patch";
    return res;
}

} // namespace Tunings
#endif
