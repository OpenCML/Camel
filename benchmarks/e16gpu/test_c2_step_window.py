from argparse import Namespace
import unittest

from c2_cuda import camel_source, independent_window_traffic, whole_loop_boundary


def trace(upload=0, download=0, measured=False):
    def event(name, cat, ts, dur=0, **args):
        return dict(name=name, cat=cat, pid=1, ts=ts, dur=dur, args=args)

    events = [
        event('c2.whole_loop', 'user_annotation', 100, 50),
        event('c2.closing_fence', 'user_annotation', 130, 10),
        event('cudaDeviceSynchronize', 'cuda_runtime', 132, correlation=5),
        event('cudaDeviceSynchronize', 'cuda_runtime', 90, correlation=6),
        event('Memcpy HtoD (Pageable -> Device)', 'gpu_memcpy', 94, correlation=6, bytes=99),
    ]
    if measured:
        events.extend([
            event('cudaMemcpyAsync', 'cuda_runtime', 110, correlation=7),
            event('Memcpy HtoD (Pageable -> Device)', 'gpu_memcpy', 113, correlation=7, bytes=upload),
            event('cudaMemcpyAsync', 'cuda_runtime', 120, correlation=8),
            event('Memcpy DtoH (Device -> Pageable)', 'gpu_memcpy', 148, correlation=8, bytes=download),
            event('training update', 'kernel', 115),
        ])
    return events


def work(upload, download, waits, kernels, compiles):
    return dict(to_device_bytes=upload, to_host_bytes=download, syncs=waits, kernels=kernels,
                compiles=compiles)


class StepWindow(unittest.TestCase):
    manifest = dict(features=2, init={'a': {'shape': [2]}})

    def audit(self, *, warm=False, extra_bytes=0, extra_compiles=0, warmup_loss=1.0):
        args = Namespace(steps=2 if warm else 1, batch=2, prewindow=int(warm))
        upload = (0 if warm else 8) + args.steps * 32
        download = 8 + 8 * args.steps
        control = work(30, 15, 7, 5, 3) if warm else work(0, 0, 2, 0, 0)
        measured = work(control['to_device_bytes'] + upload + extra_bytes,
                        control['to_host_bytes'] + download, control['syncs'],
                        control['kernels'] + 3, control['compiles'] + extra_compiles)
        prefix = [1.0] if warm else []
        observations = prefix + [2.0] * args.steps
        audit = independent_window_traffic(
            self.manifest, args, measured, 2, observations, control, 2,
            [warmup_loss] if warm else [], trace(upload, download, True), observations,
            trace(), prefix)
        return audit, whole_loop_boundary(args.steps, {'whole_loop': audit}, args.prewindow)

    def test_cold_and_steady_count_only_their_own_payload_and_closing_wait(self):
        for warm in (False, True):
            with self.subTest(warm=warm):
                audit, boundary = self.audit(warm=warm)
                self.assertTrue(boundary['whole_loop_comparable'])
                self.assertEqual(boundary['steady_window_isolated'], warm)
                self.assertEqual(audit['camel']['syncs'], 1)
                self.assertEqual(audit['camel']['to_device_bytes'], 64 if warm else 40)
                self.assertEqual(audit['camel']['to_host_bytes'], 24 if warm else 16)

    def test_refuses_underflow_warmup_divergence_and_new_steady_compile(self):
        _, boundary = self.audit(warm=True, extra_bytes=-65, extra_compiles=1, warmup_loss=1.5)
        self.assertFalse(boundary['whole_loop_comparable'])
        self.assertIn('negative Camel measured minus control traffic', boundary['reasons'])
        self.assertIn('Camel measured and control warmup losses differ', boundary['reasons'])
        self.assertIn('additional or inconsistent Camel compilation in warmed window', boundary['reasons'])

    def test_torch_cpu_only_trace_produces_no_numeric_cuda_comparison(self):
        args = Namespace(steps=1, batch=2, prewindow=0)
        measured = [event for event in trace(40, 16, True) if event['cat'] == 'user_annotation']
        control = [event for event in trace() if event['cat'] == 'user_annotation']
        audit = independent_window_traffic(
            self.manifest, args, work(40, 16, 2, 3, 1), 2, [2.0], work(0, 0, 2, 0, 0), 2, [],
            measured, [2.0], control, [])
        self.assertEqual(audit['torch_unverified_observations']['to_device_bytes'], 0)
        self.assertEqual(audit['torch'], {})
        self.assertEqual(audit['differences'], {})
        self.assertFalse(whole_loop_boundary(1, {'whole_loop': audit})['whole_loop_comparable'])

    def test_default_source_keeps_the_whole_loop(self):
        self.assertNotIn('TrainingPrefix', camel_source())

    def test_independent_windows_share_the_gpu_training_function(self):
        cold = camel_source(step_windows=True, cold=True)
        steady = camel_source(step_windows=True)
        self.assertEqual(cold.partition('func setup')[0], steady.partition('func setup')[0])
        self.assertIn('#gpu\nfunc run_steps', cold)
        for case in (cold, steady):
            before, _, inside = case.partition('let (training, train_ns) = timed')
            self.assertIn('let start = start_window', before)
            self.assertIn('run_steps(', inside)
            self.assertIn('warmup, warmup + steps', inside)
            self.assertIn('return finish_control(prior)', inside)
            self.assertEqual('initial_state(model)' in inside, case == cold)


if __name__ == '__main__':
    unittest.main()
