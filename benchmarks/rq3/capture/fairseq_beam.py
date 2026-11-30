"""Port of the beam search loop of fairseq's `SequenceGenerator`.

Source: https://github.com/facebookresearch/fairseq
Commit: 3d262bb25690e4eb2e7d3c1309b1e9c406ca4b99
License: MIT (the repository's LICENSE)
Functions taken: the beam loop of `SequenceGenerator._generate` (the `while` over steps, the
`finalize_hypos` call when a hypothesis ends, `if num_remaining_sent == 0: break` and
`if self.search.stop_on_max_len and step >= max_len: break`) and `SequenceGenerator.finalize_hypos`
itself.

Only the loop and the finalization are ported: the encoder, the models, the incremental state and
the batch bookkeeping are dropped, and the search's `step` is reduced to the top-k that drives the
same two branches. The number of rounds is the data's: a step costs a round, and the loop ends when
every sentence has finished or the length bound is reached.
"""
import heapq
import math

import torch


class BeamSearchState:
    """What the loop carries between steps: the beam's scores and the tokens written so far."""

    def __init__(self, bsz, beam_size, vocab_size):
        self.bsz = bsz
        self.beam_size = beam_size
        self.vocab_size = vocab_size
        self.scores = torch.zeros(bsz * beam_size)
        self.tokens = torch.zeros(bsz * beam_size, 0, dtype=torch.long)

    def step(self, lprobs):
        """One step of the search: add the beam's scores to this step's log-probabilities and keep
        the best `beam_size` candidates over both the vocabulary and the beams."""
        total = self.scores.unsqueeze(1) + lprobs
        cand_scores, cand_indices = torch.topk(total.reshape(-1), self.beam_size)
        self.scores = cand_scores
        return cand_scores, cand_indices


def finalize_hypos(state, eos_scores, finalized, finished, beam_size):
    """`finalize_hypos`: put a finished hypothesis in its sentence's heap, and report where it went."""
    finalized_sents = []
    for i in range(len(eos_scores)):
        sent_id = i // beam_size
        heapq.heappush(finalized[sent_id], (float(eos_scores[i]), len(finalized[sent_id])))
        if len(finalized[sent_id]) >= beam_size and sent_id not in finished:
            finished.append(sent_id)
            finalized_sents.append(sent_id)
    return finalized_sents


def generate_beam(bsz=1, beam_size=2, vocab_size=8, max_len=16, eos=0):
    """The `while` of `_generate`, with the two breaks and the finalization that ends the batch."""
    state = BeamSearchState(bsz, beam_size, vocab_size)
    finalized = [[] for _ in range(bsz)]
    finished = []
    num_remaining_sent = bsz
    lprobs = torch.log_softmax(torch.randn(beam_size, vocab_size), dim=-1)
    step = 0
    while True:
        step += 1
        cand_scores, cand_indices = state.step(lprobs)
        eos_mask = cand_indices.eq(eos) & cand_scores.ne(-math.inf)
        eos_scores = torch.masked_select(cand_scores, eos_mask)
        finalized_sents = []
        if eos_scores.numel() > 0:
            finalized_sents = finalize_hypos(state, eos_scores, finalized, finished, beam_size)
            num_remaining_sent -= len(finalized_sents)
        if num_remaining_sent == 0:
            break
        if step >= max_len:
            break
    return step, num_remaining_sent, len(finalized[0])