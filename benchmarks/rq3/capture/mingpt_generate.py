"""Port of `generate` from minGPT's `mingpt/model.py`.

Source: https://github.com/karpathy/minGPT
Commit: 37baab71b9abea1b76ab957409a1cc2fbfba8a26
License: MIT (the repository's LICENSE)
Functions taken: `model.generate` -- the per-token sampling loop, `torch.topk` top-k cropping,
`F.softmax`, `torch.multinomial` and the growing `torch.cat` of the running sequence.

The model is replaced by a one-layer stand-in with the same signature, so the loop, the cropping and
the sampling stay as written and only the transformer is dropped.
"""
import torch
import torch.nn as nn
import torch.nn.functional as F


class TinyModel(nn.Module):
    def __init__(self, vocab=32, block_size=16, dim=16):
        super().__init__()
        self.block_size = block_size
        self.embed = nn.Embedding(vocab, dim)
        self.head = nn.Linear(dim, vocab)

    def forward(self, idx):
        h = self.embed(idx)
        logits = self.head(h)
        return logits, None


def generate(model, idx, max_new_tokens, temperature=1.0, do_sample=False, top_k=None):
    """`mingpt/model.py::generate`, unchanged but for the model it is handed."""
    for _ in range(max_new_tokens):
        # if the sequence context is growing too long we must crop it at block_size
        idx_cond = idx if idx.size(1) <= model.block_size else idx[:, -model.block_size:]
        # forward the model to get the logits for the index in the sequence
        logits, _ = model(idx_cond)
        # pluck the logits at the final step and scale by desired temperature
        logits = logits[:, -1, :] / temperature
        # optionally crop the logits to only the top k options
        if top_k is not None:
            v, _ = torch.topk(logits, top_k)
            logits[logits < v[:, [-1]]] = -float("Inf")
        # apply softmax to convert logits to (normalized) probabilities
        probs = F.softmax(logits, dim=-1)
        # either sample from the distribution or take the most likely element
        if do_sample:
            idx_next = torch.multinomial(probs, num_samples=1)
        else:
            _, idx_next = torch.topk(probs, k=1, dim=-1)
        # append sampled index to the running sequence and continue
        idx = torch.cat((idx, idx_next), dim=1)

    return idx