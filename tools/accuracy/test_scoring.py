"""Unit tests for the Step 0 scoring (no models needed).

    uv run --project tools python -m unittest discover -s tools/accuracy
"""

import tempfile
import unittest
from pathlib import Path

import numpy as np

from answers import AnswerKeyError, load_answers
from scoring import (BROKEN, BUTTON, OK, key_category, score_beat1, score_key, score_sections,
                     score_tempo)


def grid(bpm, n=200, start=0.5, meter=4, first_downbeat=0):
    beats = start + np.arange(n) * 60.0 / bpm
    return beats, beats[first_downbeat::meter]


class TempoTests(unittest.TestCase):
    def test_correct_half_double_wrong(self):
        b, _ = grid(120)
        self.assertEqual(score_tempo(120, b).category, "correct")
        self.assertEqual(score_tempo(121.5, b).category, "correct")      # within 2%
        self.assertEqual(score_tempo(60, b).category, "double")
        self.assertEqual(score_tempo(60, b).outcome, BUTTON)
        self.assertEqual(score_tempo(240, b).category, "half")
        self.assertEqual(score_tempo(100, b).outcome, BROKEN)
        self.assertEqual(score_tempo(120, np.array([1.0])).category, "no_beats")


class Beat1Tests(unittest.TestCase):
    def test_correct(self):
        b, d = grid(120)
        r = score_beat1([0.5, 0.5 + 40 * 0.5], b, d, 4)
        self.assertEqual((r.category, r.outcome), ("correct", OK))

    def test_within_tolerance(self):
        b, d = grid(120)
        self.assertEqual(score_beat1([0.55], b, d, 4).category, "correct")

    def test_shift(self):
        b, d = grid(120, first_downbeat=1)           # tracker puts Beat 1 one beat late
        r = score_beat1([0.5 + 4 * 0.5], b, d, 4)    # real Beat 1 is beat 4, detected bars start at 1, 5, ...
        self.assertEqual((r.category, r.outcome), ("shift", BUTTON))
        self.assertEqual(r.shift, -1)                # detected one beat late
        b, d = grid(120, first_downbeat=3)
        self.assertEqual(score_beat1([0.5 + 4 * 0.5], b, d, 4).shift, 1)

    def test_off_grid(self):
        b, d = grid(120)
        r = score_beat1([0.75], b, d, 4)             # half way between beats
        self.assertEqual((r.category, r.outcome), ("off_grid", BROKEN))

    def test_inconsistent(self):
        b, d = grid(120)
        r = score_beat1([0.5, 0.5 + 41 * 0.5], b, d, 4)   # right once, then a beat off
        self.assertEqual((r.category, r.outcome), ("inconsistent", BROKEN))


class KeyTests(unittest.TestCase):
    def test_categories(self):
        self.assertEqual(key_category("A minor", "A minor"), "exact")
        self.assertEqual(key_category("A minor", "C major"), "relative")
        self.assertEqual(key_category("C major", "A minor"), "relative")
        self.assertEqual(key_category("A minor", "A major"), "parallel")
        self.assertEqual(key_category("C major", "G major"), "fifth")
        self.assertEqual(key_category("C major", "F major"), "fifth")
        self.assertEqual(key_category("C major", "D major"), "other")

    def test_flats_and_weighted(self):
        r = score_key("Bb minor", "A# minor")
        self.assertEqual((r.category, r.weighted, r.outcome), ("exact", 1.0, OK))
        self.assertAlmostEqual(score_key("C major", "G major").weighted, 0.5)
        self.assertAlmostEqual(score_key("C major", "A minor").weighted, 0.3)


class SectionTests(unittest.TestCase):
    def test_perfect_and_mapped_labels(self):
        ref = [(0.0, "intro"), (10.0, "verse"), (40.0, "drop"), (70.0, "outro")]
        est = [(0.0, 10.2, "intro"), (10.2, 40.0, "verse"), (40.0, 70.0, "chorus"), (70.0, 90.0, "outro")]
        r = score_sections(ref, est, 90.0)
        self.assertAlmostEqual(r.boundary_f, 1.0)
        self.assertGreater(r.label_accuracy, 0.99)

    def test_missed_boundary(self):
        ref = [(0.0, "intro"), (10.0, "verse"), (40.0, "chorus")]
        est = [(0.0, 40.0, "verse"), (40.0, 60.0, "chorus")]
        r = score_sections(ref, est, 60.0)
        self.assertAlmostEqual(r.boundary_recall, 0.5)
        self.assertAlmostEqual(r.boundary_precision, 1.0)


class AnswerKeyTests(unittest.TestCase):
    def test_example_file_loads(self):
        songs = load_answers(Path(__file__).with_name("answers.example.toml"))
        self.assertEqual(len(songs), 2)
        self.assertEqual(songs[0].sections[1].label, "verse")

    def test_errors(self):
        bad = '[[song]]\nfile = "a.mp3"\nbpm = 120\nmeter = 4\nbeat1 = [0.5]\nkey = "H minor"\n'
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "a.toml"
            p.write_text(bad)
            with self.assertRaises(AnswerKeyError):
                load_answers(p)


class Beat1OmittedTests(unittest.TestCase):
    """beat1 is optional: missing or [] means Beat 1 is not checked for that song."""

    def test_load_score_and_report(self):
        from report import SongResult, write_report

        toml = ('[[song]]\nfile = "a.mp3"\nbpm = 120\nmeter = 4\nkey = "A minor"\n'
                '[[song]]\nfile = "b.mp3"\nbpm = 120\nmeter = 4\nbeat1 = []\nkey = "A minor"\n'
                '[[song]]\nfile = "c.mp3"\nbpm = 120\nmeter = 4\nbeat1 = [0.5]\nkey = "A minor"\n')
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "a.toml"
            p.write_text(toml)
            songs = load_answers(p)
            self.assertEqual([s.beat1 for s in songs], [[], [], [0.5]])

            b, db = grid(120)
            not_given = score_beat1([], b, db, 4)
            self.assertEqual((not_given.category, not_given.outcome), ("not_given", OK))

            results = []
            for s in songs:
                r = SongResult(s.file, "", s.bpm, s.key)
                for src in ("mix", "drums"):
                    r.tempo[src] = score_tempo(s.bpm, b)
                    r.beat1[src] = score_beat1(s.beat1, b, db, s.meter)
                r.key = score_key(s.key, "A minor")
                results.append(r)
            md, _ = write_report(results, [], Path(d), "test", {})
            text = md.read_text(encoding="utf-8")
            self.assertIn("not checked for 2 songs", text)
            self.assertIn("1/1 (100%)", text)          # Beat 1 rates only over the song that has one
            self.assertNotIn("not_given", text)        # not listed as a failure

    def test_bad_beat1_still_rejected(self):
        bad = '[[song]]\nfile = "a.mp3"\nbpm = 120\nmeter = 4\nbeat1 = ["x"]\nkey = "A minor"\n'
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / "a.toml"
            p.write_text(bad)
            with self.assertRaises(AnswerKeyError):
                load_answers(p)


if __name__ == "__main__":
    unittest.main()
