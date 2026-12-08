import unittest
import chess
import chess.engine
from analyze_stockfish import classify, format_eval, split_score
from review_stockfish_transitions import comparison_cp_loss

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
