#!/usr/bin/env python3
"""Regression tests for the V32 match runner."""
from __future__ import annotations

import unittest

import chess

from run_match import result_at_ply_limit


class MatchLimitOutcomeTests(unittest.TestCase):
    def test_checkmate_on_final_allowed_ply_is_not_recorded_as_draw(self):
        board = chess.Board("7k/6pp/5K1Q/8/8/8/8/8 w - - 0 1")
        board.push_uci("h6g7")
        self.assertEqual(result_at_ply_limit(board), ("1-0", "CHECKMATE"))

    def test_reaching_ply_limit_without_game_over_is_draw(self):
        self.assertEqual(result_at_ply_limit(chess.Board()), ("1/2-1/2", "max_plies"))

    def test_stalemate_on_final_allowed_ply_is_recorded_as_draw(self):
        board = chess.Board("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1")
        self.assertEqual(result_at_ply_limit(board), ("1/2-1/2", "STALEMATE"))


if __name__ == "__main__":
    unittest.main()
