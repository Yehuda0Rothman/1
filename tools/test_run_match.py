#!/usr/bin/env python3
"""Regression tests for the V32 match runner."""
from __future__ import annotations

import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

import chess

from run_match import UciEngine, opening_position, play, result_at_ply_limit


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



class OpeningPositionValidationTests(unittest.TestCase):
    def test_null_uci_move_is_rejected(self):
        with self.assertRaisesRegex(RuntimeError, "illegal opening move 0000 in Null opening"):
            opening_position("Null opening", ["0000"])

    def test_legal_opening_sequence_is_accepted(self):
        board = opening_position("Two-ply test", ["e2e4", "e7e5"])
        self.assertEqual(len(board.move_stack), 2)
        self.assertEqual(board.turn, chess.WHITE)


class UciStartupCleanupTests(unittest.TestCase):
    def test_failed_handshake_closes_child_process(self):
        process = Mock()
        process.poll.return_value = None

        with patch("run_match.subprocess.Popen", return_value=process):
            with patch.object(UciEngine, "wait_for", side_effect=TimeoutError("handshake failed")):
                with self.assertRaisesRegex(TimeoutError, "handshake failed"):
                    UciEngine("fake-engine", "fake", 16, [], None)

        process.stdin.write.assert_any_call(b"uci\n")
        process.stdin.write.assert_any_call(b"quit\n")
        process.wait.assert_called_once_with(timeout=5)

    def test_first_engine_is_closed_when_second_engine_fails_to_start(self):
        first_engine = Mock()
        with tempfile.TemporaryDirectory() as folder:
            args = SimpleNamespace(
                output_prefix=f"{folder}/match",
                engine_a="engine-a", engine_b="engine-b",
                name_a="A", name_b="B", hash_mb=16,
                option_a=[], option_b=[], cwd_a=None, cwd_b=None,
            )
            with patch("run_match.UciEngine", side_effect=[first_engine, RuntimeError("startup failed")]):
                with self.assertRaisesRegex(RuntimeError, "startup failed"):
                    play(args)

        first_engine.close.assert_called_once_with()


if __name__ == "__main__":
    unittest.main()
