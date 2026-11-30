"""Port of the episode loop of `reinforcement_learning/reinforce.py`.

Source: https://github.com/pytorch/examples
Commit: acc295dc7b90714f1bf47f06004fc19a7fe235c4
License: BSD-3-Clause (the repository's LICENSE)
Functions taken: `select_action`, `finish_episode`, and the episode loop of `main`
(`for t in range(1, 10000)` with `if terminated or truncated: break`).

The loop's length is the environment's: it stops when the episode ends, which is a fact about the
run and not about the source. The environment is replaced by a two-state stand-in so that the port
keeps the control flow and drops only the simulator.
"""
import torch
import torch.nn as nn
import torch.nn.functional as F
from torch.distributions import Categorical


class Policy(nn.Module):
    def __init__(self, hidden=16):
        super().__init__()
        self.affine1 = nn.Linear(4, hidden)
        self.affine2 = nn.Linear(hidden, 2)

    def forward(self, x):
        x = F.relu(self.affine1(x))
        action_scores = self.affine2(x)
        return F.softmax(action_scores, dim=1)


class StandInEnv:
    """Two states; the episode ends after a number of steps the run picks."""

    def __init__(self, length):
        self.length = length

    def run(self, policy, steps_done):
        state = torch.zeros(1, 4)
        reward = torch.zeros(())
        terminated = False
        t = 0
        for t in range(1, 10000):  # the source's bound; the break is the environment's
            action = policy(state).multinomial(num_samples=1)
            state = torch.roll(state, shifts=int(action.item()) + 1, dims=1)
            reward = reward + state[0, 0]
            if t >= self.length:
                terminated = True
                break
        return t, reward, terminated


def select_action(policy, state):
    probs = policy(state)
    m = Categorical(probs)
    return m.sample()


def finish_episode(policy, rewards, optimizer):
    R = 0
    policy_loss = []
    returns = []
    for r in rewards[::-1]:
        R = r + 0.99 * R
        returns.insert(0, R)
    returns = torch.tensor(returns)
    returns = (returns - returns.mean()) / (returns.std() + 1e-9)
    for log_prob, R in zip(policy.saved_log_probs, returns):
        policy_loss.append(-log_prob * R)
    optimizer.zero_grad()
    loss = torch.cat(policy_loss).sum()
    loss.backward()
    optimizer.step()


def episode(policy, optimizer, length):
    """One episode: the `for t in range(1, 10000)` loop of the source, with its `break`."""
    state = torch.zeros(1, 4)
    rewards = []
    for t in range(1, 10000):  # Don't infinite loop while learning
        action = select_action(policy, state)
        state = torch.roll(state, shifts=int(action.item()) + 1, dims=1)
        rewards.append(state[0, 0])
        if t >= length:
            break
    return t, torch.stack(rewards).sum()