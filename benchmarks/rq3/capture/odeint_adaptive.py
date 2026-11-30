"""Port of the adaptive step-size loop of torchdiffeq.

Source: https://github.com/rtqichen/torchdiffeq
Commit: 657943acefa826ef04c025ebeb1ff5e9d60dc268
License: MIT (the repository's LICENSE)
Functions taken: `RKAdaptiveStepsizeODESolver._advance` and `_adaptive_step` from
`torchdiffeq/_impl/rk_common.py` (the `while next_t > self.rk_state.t1` loop and the step that
follows it), and the `AdaptiveHeunSolver` tableau from `_impl/adaptive_heun.py`.

The step size is the error estimate's: the number of rounds is the run's, and each round's step is
the previous round's answer. The Butcher tableau and the error control are the source's; only the
function being integrated is a stand-in.
"""
import torch

_ADAPTIVE_HEUN_TABLEAU = {
    "alpha": torch.tensor([1.0], dtype=torch.float64),
    "beta": [torch.tensor([1.0], dtype=torch.float64)],
    "c_sol": torch.tensor([0.5, 0.5], dtype=torch.float64),
    "c_error": torch.tensor([0.5, -0.5], dtype=torch.float64),
}
_AH_C_MID = torch.tensor([0.5, 0.0], dtype=torch.float64)


def _optimal_step_size(last_step, error_ratio, safety=0.9, ifactor=10.0, dfactor=0.2, order=2):
    """The source's step-size controller, reduced to the branch that matters here."""
    if error_ratio == 0:
        return last_step * ifactor
    factor = safety * error_ratio ** (-1.0 / order)
    return last_step * min(max(factor, dfactor), ifactor)


def rk2_step(func, y0, t0, dt):
    """One adaptive Heun step: the tableau's two stages and the error estimate between them."""
    c_sol = _ADAPTIVE_HEUN_TABLEAU["c_sol"]
    c_error = _ADAPTIVE_HEUN_TABLEAU["c_error"]
    f0 = func(t0, y0)
    y_mid = y0 + dt * _AH_C_MID[0] * f0
    f_mid = func(t0 + dt * 0.5, y_mid)
    y_sol = y0 + dt * (c_sol[0] * f0 + c_sol[1] * f_mid)
    y_err = dt * (c_error[0] * f0 + c_error[1] * f_mid)
    return y_sol, y_err


class RKState:
    def __init__(self, t0, y0, dt):
        self.t0 = t0
        self.t1 = t0 + dt
        self.y0 = y0
        self.y1 = y0
        self.dt = dt
        self.f0 = None


def adaptive_step(func, state, rtol=1e-6, atol=1e-8):
    """`_adaptive_step`: take the step, then either keep it and grow it, or shrink and retry."""
    y1, y_err = rk2_step(func, state.y0, state.t0, state.dt)
    scale = atol + rtol * torch.maximum(state.y0.abs(), y1.abs())
    error_ratio = float((y_err / scale).abs().max())
    if error_ratio <= 1:
        new_dt = _optimal_step_size(state.dt, error_ratio, order=2)
        return RKState(state.t1, y1, float(new_dt)), True
    new_dt = _optimal_step_size(state.dt, error_ratio, order=2)
    return RKState(state.t0, state.y0, float(new_dt)), False


def advance(func, state, next_t, max_num_steps=1000):
    """`_advance`: `while next_t > self.rk_state.t1: self.rk_state = self._adaptive_step(...)`."""
    n_steps = 0
    while next_t > float(state.t1):
        assert n_steps < max_num_steps, f"max_num_steps exceeded ({n_steps}>={max_num_steps})"
        state, _accepted = adaptive_step(func, state)
        n_steps += 1
    return state.y1, n_steps