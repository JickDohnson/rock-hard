using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices.JavaScript;
using System.Runtime.Versioning;
using System.Text;
using YARG.Core;
using YARG.Core.Chart;
using YARG.Core.Engine.Guitar;
using YARG.Core.Engine.Guitar.Engines;
using YARG.Core.Game;
using YARG.Core.Input;
using YARG.Core.IO;

namespace RhythmBridge
{
    /// <summary>
    /// The JavaScript-facing API. The game keeps one loaded chart and one running engine.
    /// Times are seconds on the song's clock (JS derives it from Web Audio).
    /// Arrays are flat doubles so they cross into JS as one Float64Array.
    /// </summary>
    [SupportedOSPlatform("browser")]
    public static partial class Game
    {
        // Star thresholds as multiples of the chart's base score (1 to 5 stars, then gold), from YARG's
        // FiveFretGuitarPlayer and BasePlayer. Since YARG.Core's version 12 the base score includes the note
        // multiplier, so these are the current values; the older, ~4x larger ones made high stars out of
        // reach, most of all on easier charts with little star power.
        static readonly float[] GuitarStarThresholds = { 0.06f, 0.12f, 0.2f, 0.47f, 0.78f, 1.15f };
        static readonly float[] BassStarThresholds = { 0.05f, 0.1f, 0.19f, 0.47f, 0.78f, 1.15f };
        static readonly float[] SoloStarThresholds = { 0.05f, 0.1f, 0.2f, 0.35f, 0.65f, 0.95f };

        // Guitar and bass parts only (no keys or drums).
        static readonly Instrument[] FiveFret =
        {
            Instrument.FiveFretGuitar, Instrument.FiveFretBass, Instrument.FiveFretRhythm,
            Instrument.FiveFretCoopGuitar,
            // Five-lane keys, played like guitar (the Fortnite Festival pad conversions put the vocals pad
            // chart here).
            Instrument.Keys,
        };

        // Event kinds reported by Update(), each followed by one value.
        const int EvHit = 1, EvMiss = 2, EvOverstrum = 3, EvPhraseHit = 4, EvStarPower = 5,
                  EvStarPowerReady = 6, EvSustainStart = 7, EvSustainEnd = 8, EvComboReset = 9, EvPhraseMiss = 10,
                  EvSoloStart = 11, EvSoloProgress = 12, EvSoloEnd = 13,
                  EvCodaStart = 14, EvCodaLane = 15, EvCodaEnd = 16;

        static SongChart? _chart;
        static YargFiveFretGuitarEngine? _engine;
        static List<GuitarNote>? _notes;
        static readonly List<double> _events = new();
        static int _overstrums;
        static YARG.Core.Engine.SoloSection? _solo;          // the solo being played, for its progress
        static int _soloHits;
        static YARG.Core.Engine.CodaSection? _coda;          // the Big Rock Ending being played
        static List<Phrase>? _phrases;                       // the started track's phrases

        /// <summary>
        /// Parses a chart. <paramref name="data"/> is notes.mid bytes or notes.chart text (UTF-8).
        /// Returns JSON: {"ok":true,"tracks":[{"instrument":0,"difficulties":[4,3]}]} or {"ok":false,"error":"..."}.
        /// </summary>
        [JSExport]
        public static string Load(byte[] data, bool isMidi, int hopoFrequency, int sustainCutoff)
        {
            try
            {
                _engine = null;
                _notes = null;
                if (isMidi)
                {
                    var settings = ParseSettings.Default_Midi;
                    if (hopoFrequency > 0) settings.HopoThreshold = hopoFrequency;
                    if (sustainCutoff > 0) settings.SustainCutoffThreshold = sustainCutoff;
                    using var stream = new MemoryStream(data, writable: false);
                    var midi = MoonscraperChartEditor.Song.IO.MidFileLoader.LoadMidiFile(stream);
                    _chart = SongChart.FromMidi(settings, midi);
                }
                else
                {
                    var settings = ParseSettings.Default_Chart;
                    if (hopoFrequency > 0) settings.HopoThreshold = hopoFrequency;
                    if (sustainCutoff > 0) settings.SustainCutoffThreshold = sustainCutoff;
                    var text = DecodeText(data);
                    _chart = SongChart.FromDotChart(settings, text.AsSpan());
                }

                var sb = new StringBuilder("{\"ok\":true,\"tracks\":[");
                bool firstTrack = true;
                foreach (var instrument in FiveFret)
                {
                    var track = _chart.GetFiveFretTrack(instrument);
                    var diffs = new List<int>();
                    // Difficulty is a byte enum: count with an int so the loop can end below zero.
                    for (int d = (int) Difficulty.ExpertPlus; d >= (int) Difficulty.Beginner; d--)
                    {
                        if (track.TryGetDifficulty((Difficulty) d, out var diff) && diff.Notes.Count > 0)
                            diffs.Add(d);
                    }
                    if (diffs.Count == 0) continue;
                    if (!firstTrack) sb.Append(',');
                    firstTrack = false;
                    sb.Append("{\"instrument\":").Append((int) instrument).Append(",\"difficulties\":[")
                      .Append(string.Join(",", diffs)).Append("]}");
                }
                sb.Append("],\"length\":").Append(ChartLength().ToString("R", CultureInfo.InvariantCulture)).Append('}');
                return sb.ToString();
            }
            catch (Exception ex)
            {
                _chart = null;
                return "{\"ok\":false,\"error\":" + JsonString(ex.GetType().Name + ": " + ex.Message) + "}";
            }
        }

        /// <summary>Creates the engine for one track. Returns the number of notes, or -1 if missing.
        /// modifiers: YARG's guitar modifiers (YARG.Core.Game.Modifier bits): 1 all strums, 2 all HOPOs,
        /// 4 all taps, 8 HOPOs to taps, 16 taps to HOPOs (one of those at most), 2048 opens to greens.
        /// Practice: with practiceEnd > practiceStart (seconds), only the notes in that stretch are played,
        /// like YARG's practice sections.</summary>
        [JSExport]
        public static int Start(int instrument, int difficulty, int modifiers, double practiceStart, double practiceEnd)
        {
            if (_chart is null) return -1;
            var track = _chart.GetFiveFretTrack((Instrument) instrument);
            if (!track.TryGetDifficulty((Difficulty) difficulty, out var diff)) return -1;

            var notes = diff.Clone();
            foreach (var note in notes.Notes)
                foreach (var sub in note.AllNotes)
                    sub.ResetNoteState();
            var mods = (Modifier) modifiers;
            if (mods.HasFlag(Modifier.AllStrums)) notes.ConvertToGuitarType(GuitarNoteType.Strum);
            else if (mods.HasFlag(Modifier.AllHopos)) notes.ConvertToGuitarType(GuitarNoteType.Hopo);
            else if (mods.HasFlag(Modifier.AllTaps)) notes.ConvertToGuitarType(GuitarNoteType.Tap);
            else if (mods.HasFlag(Modifier.HoposToTaps)) notes.ConvertFromTypeToType(GuitarNoteType.Hopo, GuitarNoteType.Tap);
            else if (mods.HasFlag(Modifier.TapsToHopos)) notes.ConvertFromTypeToType(GuitarNoteType.Tap, GuitarNoteType.Hopo);
            if (mods.HasFlag(Modifier.OpensToGreens)) notes.ConvertFromOpenToGreen(_chart.SyncTrack);
            if (practiceEnd > practiceStart)
            {
                // A fresh copy: the notes link to their neighbours, and the engine follows those links (a note
                // before the section would count as missed).
                var inRange = notes.Notes.FindAll(n => n.Time >= practiceStart && n.Time < practiceEnd).DuplicateNotes();
                notes = new InstrumentDifficulty<GuitarNote>(notes.Instrument, notes.Difficulty, inRange, notes.Phrases, notes.TextEvents, notes.RangeShiftEvents);
            }

            bool isBass = (Instrument) instrument == Instrument.FiveFretBass;
            // YARG's "Casual" hit engine preset (EnginePreset.Casual.FiveFretGuitar): no anti-ghosting,
            // infinite front end, wider strum leniency and lane autohit windows. EnginePreset.Casual itself
            // can't be used in the browser: EnginePreset's static setup hashes preset names with MD5, which
            // browsers don't provide, so the same values are set on the nested preset directly.
            var preset = new EnginePreset.FiveFretGuitarPreset
            {
                AntiGhosting = false,
                InfiniteFrontEnd = true,
                StrumLeniency = 0.06,
                StrumLeniencySmall = 0.03,
            };
            preset.HitWindow.LaneAutohitWindow = 0.200;
            preset.HitWindow.LaneProximityProtectionWindow = 0.100;
            var parameters = preset.Create(isBass ? BassStarThresholds : GuitarStarThresholds, SoloStarThresholds, isBass);
            var engine = new YargFiveFretGuitarEngine(notes, _chart.SyncTrack, parameters, false);

            _events.Clear();
            _overstrums = 0;
            _notes = notes.Notes;
            _phrases = notes.Phrases;
            var list = _notes;
            // Sustain and phrase events give the note, not its index; parents are what JS indexes.
            int IndexOf(GuitarNote n) => list.IndexOf(n.ParentOrSelf);
            void Add(int kind, double value) { _events.Add(kind); _events.Add(value); }

            engine.OnNoteHit += (index, _) => Add(EvHit, index);
            engine.OnNoteMissed += (index, _) => Add(EvMiss, index);
            engine.OnOverstrum += () => { _overstrums++; Add(EvOverstrum, 0); };
            engine.OnStarPowerPhraseHit += note => Add(EvPhraseHit, IndexOf(note));
            // A note of a star power phrase was missed: the engine turned the whole phrase into normal notes.
            engine.OnStarPowerPhraseMissed += note => Add(EvPhraseMiss, IndexOf(note));
            engine.OnStarPowerStatus += active => Add(EvStarPower, active ? 1 : 0);
            engine.OnStarPowerReady += () => Add(EvStarPowerReady, 0);
            engine.OnSustainStart += note => Add(EvSustainStart, IndexOf(note));
            // Sustain end: note index * 2 + 1 when held to the end, + 0 when let go early.
            engine.OnSustainEnd += (note, _, finished) => Add(EvSustainEnd, IndexOf(note) * 2 + (finished ? 1 : 0));
            engine.OnComboReset += () => Add(EvComboReset, 0);
            // Solos: start (its note count), progress (notes hit so far, from Update), end (the bonus points).
            engine.OnSoloStart += solo => { if (solo.NoteCount == 0) return; _solo = solo; _soloHits = 0; Add(EvSoloStart, solo.NoteCount); };
            engine.OnSoloEnd += solo =>
            {
                if (_solo is null) return;
                Add(EvSoloProgress, solo.NotesHit);
                Add(EvSoloEnd, solo.SoloBonus);
                _solo = null;
            };
            _solo = null;
            // Big Rock Ending (a coda): its notes aren't played; frets pressed during it bank a bonus, which is
            // kept only if the notes after it are hit. YARG's EngineManager awards it when the coda ends; with
            // one engine and no manager, that's done here.
            void OnLane(int lane) => Add(EvCodaLane, lane is >= 0 and < 5 ? lane : 5);   // 5: open
            engine.OnCodaStart += coda =>
            {
                _coda = coda;
                coda.OnLaneHit += OnLane;
                Add(EvCodaStart, 0);
            };
            engine.OnCodaEnd += coda =>
            {
                coda.OnLaneHit -= OnLane;
                bool success = engine.CodaSuccess;
                int bonus = engine.CurrentCodaBonus;
                engine.AwardCodaBonus(success);
                _coda = null;
                Add(EvCodaEnd, success ? bonus : -1);
            };
            if (_coda is not null) _coda.OnLaneHit -= OnLane;
            _coda = null;
            engine.Reset();

            _engine = engine;
            return _notes.Count;
        }

        /// <summary>
        /// Notes of the started track, 6 values each:
        /// time, end time, fret mask (bit 0 = green .. bit 4 = orange, bit 6 = open), type (0 strum, 1 HOPO, 2 tap),
        /// star power (0/1), sustain (0/1). Index i matches the engine's note index in hit/miss events.
        /// </summary>
        [JSExport]
        public static double[] Notes()
        {
            if (_notes is null) return Array.Empty<double>();
            var result = new double[_notes.Count * 6];
            for (int i = 0; i < _notes.Count; i++)
            {
                var n = _notes[i];
                int o = i * 6;
                result[o] = n.Time;
                result[o + 1] = n.TimeEnd;
                result[o + 2] = n.NoteMask;
                result[o + 3] = n.IsTap ? 2 : n.IsHopo ? 1 : 0;
                result[o + 4] = n.IsStarPower ? 1 : 0;
                result[o + 5] = n.IsSustain ? 1 : 0;
            }
            return result;
        }

        /// <summary>
        /// Big Rock Endings of the started track: pairs of (start, end) seconds, then one flag per note in
        /// Notes() order (1 = under a Big Rock Ending: not drawn, can't be hit or missed).
        /// </summary>
        [JSExport]
        public static double[] Codas()
        {
            if (_notes is null || _engine is null) return Array.Empty<double>();
            var phrases = new List<double>();
            foreach (var phrase in _phrases!)
                if (phrase.Type == PhraseType.BigRockEnding) { phrases.Add(phrase.Time); phrases.Add(phrase.TimeEnd); }
            var result = new double[1 + phrases.Count + _notes.Count];
            result[0] = phrases.Count / 2;
            phrases.CopyTo(result, 1);
            for (int i = 0; i < _notes.Count; i++) result[1 + phrases.Count + i] = _notes[i].IsBigRockEnding ? 1 : 0;
            return result;
        }

        /// <summary>
        /// Breaks of the started track, pairs of (start, end) seconds: stretches of at least
        /// WaitCountdown.MIN_SECONDS (9 s) without notes, worked out like YARG.Core's
        /// BaseEngine.GetWaitCountdowns (from the end of the last note, every chord note's sustain counted;
        /// none in or after a Big Rock Ending). The game shows a countdown during them.
        /// </summary>
        [JSExport]
        public static double[] Breaks()
        {
            if (_notes is null || _phrases is null) return Array.Empty<double>();
            double coda = double.MaxValue;
            foreach (var p in _phrases)
                if (p.Type == PhraseType.BigRockEnding) { coda = Math.Min(coda, p.Time); }
            var result = new List<double>();
            double latestEnd = 0;
            foreach (var parent in _notes)
            {
                if (parent.Time - latestEnd >= WaitCountdown.MIN_SECONDS && latestEnd < coda)
                {
                    result.Add(latestEnd);
                    result.Add(Math.Min(parent.Time, coda));
                }
                foreach (var child in parent.AllNotes) latestEnd = Math.Max(latestEnd, child.TimeEnd);
            }
            return result.ToArray();
        }

        /// <summary>The bonus banked so far in the Big Rock Ending being played (0 outside one).</summary>
        [JSExport]
        public static int CodaBonus() => _engine is not null && _coda is not null ? _engine.CurrentCodaBonus : 0;

        /// <summary>
        /// Whether each note of the started track is still a star power note (1) or not (0), in Notes() order.
        /// Read after a "phrase missed" event, when the engine has turned a phrase back into normal notes.
        /// </summary>
        [JSExport]
        public static byte[] StarFlags()
        {
            if (_notes is null) return Array.Empty<byte>();
            var result = new byte[_notes.Count];
            for (int i = 0; i < _notes.Count; i++) result[i] = (byte) (_notes[i].IsStarPower ? 1 : 0);
            return result;
        }

        /// <summary>The chart's sections (practice sections) as JSON: [{"t":time,"n":"name"},...].</summary>
        [JSExport]
        public static string Sections()
        {
            if (_chart is null) return "[]";
            var sb = new StringBuilder("[");
            for (int i = 0; i < _chart.Sections.Count; i++)
            {
                var sec = _chart.Sections[i];
                if (i > 0) sb.Append(',');
                sb.Append("{\"t\":").Append(sec.Time.ToString("R", CultureInfo.InvariantCulture)).Append(",\"n\":").Append(JsonString(sec.Name)).Append('}');
            }
            return sb.Append(']').ToString();
        }

        /// <summary>Beat lines, 2 values each: time, kind (0 measure, 1 strong, 2 weak).</summary>
        [JSExport]
        public static double[] Beats()
        {
            if (_chart is null) return Array.Empty<double>();
            var lines = _chart.SyncTrack.Beatlines;
            var result = new double[lines.Count * 2];
            for (int i = 0; i < lines.Count; i++)
            {
                result[i * 2] = lines[i].Time;
                result[i * 2 + 1] = (int) lines[i].Type;
            }
            return result;
        }

        /// <summary>
        /// The song's lyrics (the chart's lyrics track) as JSON:
        /// [{"t":start,"e":end,"w":[[time,"text",join],...]},...] where text is cleaned with YARG's
        /// LyricSymbols.StripForLyrics and join is 0 (space after), 1 (joined to the next syllable) or
        /// 2 (hyphenated to the next syllable). Empty array if the chart has no lyrics.
        /// </summary>
        [JSExport]
        public static string Lyrics()
        {
            if (_chart is null || _chart.Lyrics.IsEmpty) return "[]";
            var sb = new StringBuilder("[");
            bool firstPhrase = true;
            foreach (var phrase in _chart.Lyrics.Phrases)
            {
                var words = new StringBuilder();
                bool firstWord = true;
                foreach (var lyric in phrase.Lyrics)
                {
                    string text = LyricSymbols.StripForLyrics(lyric.Text);
                    if (string.IsNullOrWhiteSpace(text)) continue;
                    if (!firstWord) words.Append(',');
                    firstWord = false;
                    int join = lyric.HyphenateWithNext ? 2 : lyric.JoinWithNext ? 1 : 0;
                    words.Append('[').Append(lyric.Time.ToString("R", CultureInfo.InvariantCulture)).Append(',')
                        .Append(JsonString(text)).Append(',').Append(join).Append(']');
                }
                if (firstWord) continue;   // a phrase with nothing to show
                if (!firstPhrase) sb.Append(',');
                firstPhrase = false;
                sb.Append("{\"t\":").Append(phrase.Time.ToString("R", CultureInfo.InvariantCulture))
                  .Append(",\"e\":").Append(phrase.TimeEnd.ToString("R", CultureInfo.InvariantCulture))
                  .Append(",\"w\":[").Append(words).Append("]}");
            }
            return sb.Append(']').ToString();
        }

        /// <summary>
        /// The started engine's hit window in seconds: [early, late], how long before and after a note's time
        /// it can still be hit (YARG's HitWindowSettings.GetFrontEnd/GetBackEnd over the full window). With a
        /// dynamic window this is its widest. Empty before a part is started.
        /// </summary>
        [JSExport]
        public static double[] HitWindow()
        {
            if (_engine is null) return Array.Empty<double>();
            var w = _engine.BaseParameters.HitWindow;
            return new[] { -w.GetFrontEnd(w.MaxWindow), w.GetBackEnd(w.MaxWindow) };
        }

        /// <summary>Queues a button change. Actions follow YARG's GuitarAction (0-4 frets, 6 strum up, 7 strum down, 9 star power).</summary>
        [JSExport]
        public static void Input(double time, int action, bool pressed)
        {
            if (_engine is null) return;
            var input = new GameInput(time, action, pressed);
            _engine.QueueInput(ref input);
        }

        /// <summary>
        /// Advances the engine to <paramref name="time"/>. Returns:
        /// [score, combo, multiplier, notesHit, totalNotes, starPowerBar (0-1), starPowerActive, stars, overstrums,
        ///  then pairs of (event kind, value) since the last call: 1 hit (note index), 2 missed (note index),
        ///  3 overstrum, 4 star power phrase completed (note index), 5 star power on/off (1/0), 6 star power ready,
        ///  7 sustain started (note index), 8 sustain ended (note index * 2 + 1 if held to the end), 9 combo reset,
        ///  10 star power phrase missed (note index; read StarFlags() for the notes it took),
        ///  11 solo started (its note count), 12 solo progress (notes hit so far), 13 solo ended (bonus points),
        ///  14 Big Rock Ending started, 15 BRE lane hit (lane 0-4, 5 open), 16 BRE ended (bonus kept, -1 if lost)].
        /// </summary>
        [JSExport]
        public static double[] Update(double time)
        {
            if (_engine is null) return Array.Empty<double>();
            _engine.Update(time);
            if (_solo is not null && _solo.NotesHit != _soloHits) { _soloHits = _solo.NotesHit; _events.Add(EvSoloProgress); _events.Add(_soloHits); }
            var s = _engine.EngineStats;
            var result = new double[9 + _events.Count];
            result[0] = s.TotalScore;
            result[1] = s.Combo;
            result[2] = s.ScoreMultiplier;
            result[3] = s.NotesHit;
            result[4] = s.TotalNotes;
            result[5] = _engine.GetStarPowerBarAmount();
            result[6] = s.IsStarPowerActive ? 1 : 0;
            result[7] = s.Stars;
            result[8] = _overstrums;
            for (int i = 0; i < _events.Count; i++) result[9 + i] = _events[i];
            _events.Clear();
            return result;
        }

        static double ChartLength()
        {
            if (_chart is null) return 0;
            double end = 0;
            foreach (var instrument in FiveFret)
            {
                var track = _chart.GetFiveFretTrack(instrument);
                for (int d = (int) Difficulty.Beginner; d <= (int) Difficulty.ExpertPlus; d++)
                {
                    if (track.TryGetDifficulty((Difficulty) d, out var diff) && diff.Notes.Count > 0)
                        end = Math.Max(end, diff.Notes[^1].TimeEnd);
                }
            }
            return end;
        }

        static string DecodeText(byte[] data)
        {
            // .chart files are UTF-8 (sometimes with a BOM) or UTF-16.
            if (data.Length >= 2 && data[0] == 0xFF && data[1] == 0xFE) return Encoding.Unicode.GetString(data, 2, data.Length - 2);
            if (data.Length >= 2 && data[0] == 0xFE && data[1] == 0xFF) return Encoding.BigEndianUnicode.GetString(data, 2, data.Length - 2);
            if (data.Length >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) return Encoding.UTF8.GetString(data, 3, data.Length - 3);
            return Encoding.UTF8.GetString(data);
        }

        static string JsonString(string s)
        {
            var sb = new StringBuilder("\"");
            foreach (var c in s)
            {
                switch (c)
                {
                    case '"': sb.Append("\\\""); break;
                    case '\\': sb.Append("\\\\"); break;
                    case '\n': sb.Append("\\n"); break;
                    case '\r': break;
                    default:
                        if (c < 0x20) sb.Append("\\u").Append(((int) c).ToString("x4"));
                        else sb.Append(c);
                        break;
                }
            }
            return sb.Append('"').ToString();
        }
    }
}
