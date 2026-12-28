# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of tools/check_ai_constants.py (run by CI's checks job)."""
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_ai_constants  # noqa: E402

OLD = "engine/sim/src/ai/ai_military.cpp"
NEW = "engine/sim/src/ai/ai_landing.cpp"


def diff(path, removed, added):
    text = f"diff --git a/{path} b/{path}\n--- a/{path}\n+++ b/{path}\n@@ -10,{len(removed)} +10,{len(added)} @@\n"
    return text + "".join(f"-{r}\n" for r in removed) + "".join(f"+{a}\n" for a in added)


class CheckAiConstantsTest(unittest.TestCase):
    def test_a_new_number_and_a_new_name_fail(self):
        hits = check_ai_constants.check(diff(NEW, [], ["    constexpr int kReach = 7;"]), [])
        self.assertEqual(len(hits), 2)

    def test_a_line_moved_out_of_a_listed_file_passes(self):
        line = "    constexpr int kReach = 7;"
        text = diff(OLD, [line], []) + diff(NEW, [], [line])
        self.assertEqual(check_ai_constants.check(text, [("7", OLD), ("kReach", OLD)]), [])

    def test_a_moved_line_does_not_pay_for_a_second_one(self):
        line = "    if (near > 7) {"
        text = diff(OLD, [line], []) + diff(NEW, [], [line, line])
        self.assertEqual(len(check_ai_constants.check(text, [])), 1)


if __name__ == "__main__":
    unittest.main()
