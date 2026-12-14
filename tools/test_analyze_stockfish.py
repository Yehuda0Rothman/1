import subprocess
import sys
import tempfile
import unittest
from io import StringIO
from pathlib import Path
from unittest.mock import Mock, patch

import chess
import chess.engine

from analyze_stockfish import (
    MATE_REVIEW_CLASSES, comparison_cp_loss, classify, configured_stockfish_engine,
    deep_review, format_eval, pv_san, split_score, summarize_player_rows,
)
from review_stockfish_transitions import (
    assess, load_review_inputs, review_candidates,
    select_unreviewed_cp_losses, write_assessment_table,
)

class ReviewCliSmokeTests(unittest.TestCase):
    def test_review_scripts_accept_help_and_expose_shared_options(self):
        scripts = (
            "review_stockfish_transitions.py",
            "review_stockfish_cp_losses.py",
            "review_stockfish_lost_games.py",
        )
        for script in scripts:
            with self.subTest(script=script):
                result = subprocess.run(
                    [sys.executable, str(Path(__file__).with_name(script)), "--help"],
                    check=True,
                    capture_output=True,
                    text=True,
                    timeout=15,
                )
                for option in ("--input-dir", "--engine", "--output", "--depth", "--threads", "--hash"):
                    self.assertIn(option, result.stdout)


class ReviewInputLoadingTests(unittest.TestCase):
    def test_shared_loader_reads_moves_and_marks_prior_reviews_by_game_and_ply(self):
        with tempfile.TemporaryDirectory() as folder:
            input_dir = Path(folder)
            (input_dir / "moves.csv").write_text(
                "game,ply,uci\n1,7,e2e4\n1,9,d2d4\n2,3,g1f3\n",
                encoding="utf-8",
            )
            (input_dir / "critical-move-review.csv").write_text(
                "game,ply,assessment\n1,7,confirmed_blunder\n2,3,reviewed\n",
                encoding="utf-8",
            )

            moves, seen = load_review_inputs(input_dir)

        self.assertEqual([row["uci"] for row in moves], ["e2e4", "d2d4", "g1f3"])
        self.assertEqual(seen, {(1, 7), (2, 3)})


class UnreviewedLossSelectionTests(unittest.TestCase):
    def test_filters_reviewed_and_below_threshold_losses_then_sorts(self):
        moves = [
            {"game": "1", "ply": "3", "eval_loss_cp": "600"},
            {"game": "2", "ply": "5", "eval_loss_cp": "200"},
            {"game": "3", "ply": "7", "eval_loss_cp": "500"},
            {"game": "4", "ply": "1", "eval_loss_cp": "199"},
            {"game": "5", "ply": "2", "eval_loss_cp": ""},
        ]

        candidates = select_unreviewed_cp_losses(moves, {(1, 3)}, 200)

        self.assertEqual(
            [(row["game"], row["ply"]) for row in candidates],
            [("3", "7"), ("2", "5")],
        )


class StockfishEngineLifecycleTests(unittest.TestCase):
    def test_configures_engine_and_quits_after_normal_use(self):
        engine = Mock()

        with patch(
            "analyze_stockfish.chess.engine.SimpleEngine.popen_uci",
            return_value=engine,
        ) as popen:
            with configured_stockfish_engine(Path("stockfish"), 3, 768) as opened:
                self.assertIs(opened, engine)

        popen.assert_called_once()
        engine.configure.assert_called_once_with({"Threads": 3, "Hash": 768})
        engine.quit.assert_called_once_with()

    def test_quits_engine_when_configuration_fails(self):
        engine = Mock()
        engine.configure.side_effect = RuntimeError("invalid engine option")

        with patch(
            "analyze_stockfish.chess.engine.SimpleEngine.popen_uci",
            return_value=engine,
        ):
            with self.assertRaisesRegex(RuntimeError, "invalid engine option"):
                with configured_stockfish_engine(Path("stockfish"), 2, 512):
                    self.fail("the context should not yield when configuration fails")

        engine.quit.assert_called_once_with()


class ReviewCandidateTests(unittest.TestCase):
    def test_shared_review_uses_same_root_and_classifies_cp_loss(self):
        board = chess.Board()
        best_move = chess.Move.from_uci("e2e4")
        played_move = chess.Move.from_uci("d2d4")
        engine = Mock()
        engine.id = {"name": "Fake Stockfish"}
        engine.analyse.side_effect = [
            {"score": chess.engine.PovScore(chess.engine.Cp(300), chess.WHITE), "pv": [best_move]},
            {"score": chess.engine.PovScore(chess.engine.Cp(50), chess.WHITE), "pv": [played_move]},
        ]
        row = {
            "game": "1", "opening": "Test", "ply": "1", "move_number": "1",
            "player": "White", "color": "White", "move": "d4", "uci": "d2d4",
            "stockfish_best": "e4", "eval_loss_cp": "100",
            "classification": "mistake", "eval_before": "+3.00", "eval_after": "+2.00",
            "fen_before": board.fen(),
        }

        with patch(
            "analyze_stockfish.chess.engine.SimpleEngine.popen_uci",
            return_value=engine,
        ) as popen:
            name, results = review_candidates(Path("stockfish"), [row], 20, 2, 512)

        popen.assert_called_once()
        engine.configure.assert_called_once_with({"Threads": 2, "Hash": 512})
        engine.quit.assert_called_once_with()
        self.assertEqual(name, "Fake Stockfish")
        self.assertEqual(len(results), 1)
        self.assertEqual(results[0]["review_loss_cp"], 250)
        self.assertEqual(results[0]["assessment"], "confirmed_blunder")
        self.assertEqual(results[0]["depth15_classification"], "mistake")


class DeepReviewTests(unittest.TestCase):
    def test_deep_review_reuses_same_root_comparison_and_keeps_report_fields(self):
        board = chess.Board()
        best_move = chess.Move.from_uci("e2e4")
        played_move = chess.Move.from_uci("d2d4")
        engine = Mock()
        engine.analyse.side_effect = [
            {"score": chess.engine.PovScore(chess.engine.Cp(300), chess.WHITE), "pv": [best_move]},
            {"score": chess.engine.PovScore(chess.engine.Cp(50), chess.WHITE), "pv": [played_move]},
        ]
        row = {
            "game": "1", "opening": "Test", "ply": "1", "move_number": "1",
            "player": "White", "color": "White", "move": "d4", "uci": "d2d4",
            "stockfish_best": "e4", "eval_loss_cp": "250", "classification": "blunder",
            "fen_before": board.fen(),
        }

        results = deep_review(engine, [row], depth=20, top=1)

        self.assertEqual(len(results), 1)
        self.assertEqual(results[0]["review_best_move"], "e4")
        self.assertEqual(results[0]["review_best_move_played"], 0)
        self.assertEqual(results[0]["review_loss_cp"], 250)
        self.assertEqual(results[0]["review_best_eval"], "+3.00")
        self.assertEqual(results[0]["review_played_eval"], "+0.50")


class AssessmentTableTests(unittest.TestCase):
    def test_assessment_counts_are_sorted_and_match_report_format(self):
        output = StringIO()
        results = [
            {"assessment": "confirmed_blunder"},
            {"assessment": "small_or_no_cp_loss"},
            {"assessment": "confirmed_blunder"},
        ]

        write_assessment_table(output, results)

        self.assertEqual(
            output.getvalue(),
            "| Assessment | Count |\n"
            "|---|---:|\n"
            "| confirmed_blunder | 2 |\n"
            "| small_or_no_cp_loss | 1 |\n",
        )


class PlayerSummaryTests(unittest.TestCase):
    def test_per_game_and_tournament_metrics_share_the_same_calculation(self):
        rows = [
            {"loss_cp": 40, "best": True, "class": "best_or_close"},
            {"loss_cp": None, "best": False, "class": "possible_mate_blunder"},
            {"loss_cp": -50, "best": True, "class": "good"},
            {"loss_cp": 120, "best": False, "class": "mistake"},
        ]

        self.assertEqual(
            summarize_player_rows(rows),
            {
                "moves": 4,
                "cp_scored": 3,
                "mean_positive_loss_cp": 53.3,
                "best_move_rate_pct": 50.0,
                "inaccuracies": 0,
                "mistakes": 1,
                "blunders": 0,
                "mate_transitions": 1,
                "possible_mate_blunders": 1,
            },
        )


class MateReviewClassificationTests(unittest.TestCase):
    def test_all_deep_review_mate_classes_are_shared_with_transition_review(self):
        classified = {
            classify(None, None, -5, False),
            classify(None, None, -5, True),
            classify(None, 6, None, False),
            classify(None, 6, -2, False),
        }

        self.assertEqual(classified, MATE_REVIEW_CLASSES)


class PrincipalVariationTests(unittest.TestCase):
    def test_san_conversion_uses_and_preserves_the_original_position(self):
        board = chess.Board()
        original_fen = board.fen()
        pv = [
            chess.Move.from_uci("e2e4"),
            chess.Move.from_uci("e7e5"),
        ]

        self.assertEqual(pv_san(board, pv), "e4 e5")
        self.assertEqual(board.fen(), original_fen)


class ReviewAssessmentThresholdTests(unittest.TestCase):
    def test_deep_review_uses_the_same_centipawn_boundaries(self):
        self.assertEqual(assess(None, None, None, None, False, 49), "small_or_no_cp_loss")
        self.assertEqual(assess(None, None, None, None, False, 50), "confirmed_inaccuracy")
        self.assertEqual(assess(None, None, None, None, False, 100), "confirmed_mistake")
        self.assertEqual(assess(None, None, None, None, False, 200), "confirmed_blunder")
        self.assertEqual(assess(None, None, None, None, False, -50), "played_move_scores_better")


class ScoreTests(unittest.TestCase):
    def test_cp(self):
        s=chess.engine.PovScore(chess.engine.Cp(235),chess.WHITE)
        self.assertEqual(split_score(s,chess.WHITE),(235,None))
        self.assertEqual(format_eval(235,None),"+2.35")
    def test_mate_is_not_fake_cp(self):
        w=chess.engine.PovScore(chess.engine.Mate(7),chess.WHITE)
        l=chess.engine.PovScore(chess.engine.Mate(-4),chess.WHITE)
        self.assertEqual(split_score(w,chess.WHITE),(None,7))
        self.assertEqual(split_score(l,chess.WHITE),(None,-4))
        self.assertEqual(format_eval(None,7),"M+7")
        self.assertEqual(format_eval(None,-4),"M-4")
    def test_cp_thresholds(self):
        self.assertEqual(classify(49,None,None,True),"best_or_close")
        self.assertEqual(classify(50,None,None,False),"inaccuracy")
        self.assertEqual(classify(100,None,None,False),"mistake")
        self.assertEqual(classify(200,None,None,False),"blunder")
        self.assertEqual(classify(-60,None,None,True),"good")
    def test_depth20_same_move_has_zero_loss(self):
        self.assertEqual(comparison_cp_loss(768, -1200, True), 0)

    def test_depth20_different_move_cp_loss(self):
        self.assertEqual(comparison_cp_loss(800, 250, False), 550)

    def test_depth20_mate_cannot_be_fake_cp_loss(self):
        self.assertIsNone(comparison_cp_loss(None, -200, False))

    def test_mate_transitions(self):
        self.assertEqual(classify(None,None,-5,False),"possible_mate_blunder")
        self.assertEqual(classify(None,None,-5,True),"mate_found_after_best_move")
        self.assertEqual(classify(None,6,None,False),"missed_forced_mate")
        self.assertEqual(classify(None,-3,-2,False),"already_mated_position")

if __name__=="__main__": unittest.main()
