# 官方示例：初稿与缺口

四个示例的初稿由只读对外文档的人写成，四份都在四个后端上试编译过，没有一份直接通过。这里是合并后的缺口与初稿原文；示例怎样写、怎样算对见 `docs/design/showcase/README.cn.md`。一条缺口结了就在它的行首改成"结"，写明落在哪。

"来源"里 N 是 Neural ODE，R 是强化学习，A 是智能体，P 是概率编程，数字是原清单的编号。

## 甲、语言设计，要先定规则

1. 带等待的两个调用按书写顺序串行：`now` 读时钟既是读也是写，`sleep`、`with_timeout` 都经过它，任何含等待的两个函数调用在 `clock` 上冲突，只有 `each` 能解开。（A1）
2. 结（已有规则：参考页 evaluation 第 10.1 节，不再被用到的节点不再开始，已发生的写不回滚；四后端一致）。一个已经开始的函数调用不再被用到时，体内没开始的节点还做不做；体里的写怎样算；从外面读来观察取消会不会改变它。（A3、A5）
3. 效应处理器式的变换没有合法写法：规则右边不能出现左边没有的资源，`edit` 交出的图不能改效应子句。声明一个没有实现、由变换给含义的操作也写不出来。（P1、P2、P9）
4. 给草稿加一个指定类型的形参；给被调图加形参时给调用处补实参。（P3）
5. 解构只收一层名字；赋值目标不能是元组：`let ((loss, aux), g) = …`、`(a, b) = (b, a)`。（N8、R5）
6. 只有 `while` 的循环要最终状态时初值写两遍。（N7）
7. `vmap` 条件带批的循环，各行收集出的序列长短不一时是什么。（R1）
8. 只匹配不改写的模式。（P7）
9. 带剩余参数的函数没有函数值，变换只能支持固定个数的形参。（P12）

## 乙、文档没写或前后不一致，先查实现再补

1. 穿过函数内部的流反向求导：流的有限由谁判定，轮数事先未知时每轮残差怎样存。（N1、N9）
2. 结（四后端都支持，参考页 expressions 第 2.2 节已补）。数组与标量、数组与数组的 `+ - * /`：`expressions.cn.md` 第 2.2 节的表没有列数组，`types.cn.md` 第 5.4 节只说广播。（N2、R4）
3. 结（参考页 stdlib-tensor）；`@` 的 `f64` 与带批维的转置待实现。`tensor`、`nn`、`optim` 没有参考页：`@` 从哪来、`linear` 的权重布局、`f32` 的重载、`adam` 用哪一个、逐行按下标取值。（N3、N10、R3、R4、R6）
4. 结（不用写 `as`；`loop` 里改过的 `var` 丢形状是缺陷，已派）。张量运算的结果形状未知时，返回值与结构体字段要不要写 `as`。（N4、R4）
5. 配置过的函数值、捕获了函数形参的闭包能不能求导，`split` 说的"代码未知"指什么。（N5、P11）
6. `stop_gradient`、`grad`、`vjp` 一律从 `autodiff` 导入，参考页已写明；代码里 `stop_gradient` 还在 `laws`，`autodiff` 切到库实现时一并导出。（N6、R10）
7. 虚拟时钟已补进参考页；`with_timeout` 待写。`with_timeout` 只有名字，没有签名；虚拟时钟没有开启办法。（A4、A6）
8. 等待在哪些后端上保证重叠；竞速与耗时断言能不能依靠它。（A2）
9. 一条带效应的流分给两处消费：文档说用库函数共享，没有这个函数。（A7）
10. 规则已写明，`with` 形参、成员读取、构造、常量待实现。`vmap` 与 `array::vmap` 的关系；结构体、元组怎样带批；哪些原语有批处理规则。（R8、R9）
11. `root` 字段已定、参考页已补；用户规则集给 `reinterp`、`matches` 的返回类型待实现。匹配的根节点的字段名；自己的规则集怎样写给 `reinterp`；`inline` 的实参与捕获。（P4、P6、P8）
12. 结（动态字段键可用；映射的取值没有求导规则，点名拒绝）。遍读出的字符串能不能当字段键；映射能不能求导。（P5）
13. 结（可以，按叶子规范顺序，参考页已补）。`tree_map` 的元素函数能不能带效应、按什么先后。（P10）
14. `print` 遇换行或程序结束时写出；`timed` 收捕获状态的闭包是缺陷，已派。`print` 之后是否立刻可见；`timed` 能否包住带别的资源的闭包。（A8、A11）

## 丙、库里缺的

1. `assert`：自己写的检查在没人用它的值时不执行，也没有提示。（A9）
2. 取第一个成功的，全失败时留下原因。（A10）
3. 结构体数组按字段取成一列。（R7）

## 丁、初稿

### neural-ode/main.cml

```camel
// 自适应步长 Neural ODE：Bogacki-Shampine 3(2) 嵌入对，逐步接受/拒绝，
// 穿过求解循环反向求导。按 docs/reference 写成，未经任何编译或运行。
// 标有 [G<n>] 的位置见 GAPS.md。

import { grad, with_grad, stop_gradient } from autodiff   // [G6]
import { tanh, abs, maximum } from tensor
import { sqrt, pow, clamp, min, exp, cos, sin } from math
import { mean } from array
import random
import { adam, constant, init, update } from optim         // [G10]

// ---------- 求解器 ----------

type Solve = { t: float, y: f64[?, ?], h: float, accepted: int, rejected: int }

// 一步尝试：算出 3 阶解与误差估计，接受或拒绝，并给出下一步长
with <field: (y: f64[?, ?]) => f64[?, ?], t1: float, rtol: float, atol: float>
func attempt(s: Solve) => Solve {
    let h = min(s.h, t1 - s.t)

    let k1 = field(s.y)
    let k2 = field(s.y + h * (0.5 * k1))                                  // [G2]
    let k3 = field(s.y + h * (0.75 * k2))
    let y3 = s.y + h * ((2.0 / 9.0) * k1 + (1.0 / 3.0) * k2 + (4.0 / 9.0) * k3)
    let k4 = field(y3)
    let y2 = s.y + h * ((7.0 / 24.0) * k1 + 0.25 * k2 + (1.0 / 3.0) * k3 + 0.125 * k4)

    let scaled = (y3 - y2) / (atol + rtol * maximum(abs(s.y), abs(y3)))
    // 步长控制不参与求导
    let err = stop_gradient(sqrt(mean(scaled * scaled)))
    let h_next = stop_gradient(h * clamp(0.9 * pow(err, -1.0 / 3.0), 0.2, 5.0))

    return if err <= 1.0
        then { t: s.t + h, y: y3, h: h_next, accepted: s.accepted + 1, rejected: s.rejected }
        else { t: s.t,     y: s.y, h: h_next, accepted: s.accepted,    rejected: s.rejected + 1 }
}

// 轮数由误差估计决定
with <field: (y: f64[?, ?]) => f64[?, ?], rtol: float = 0.000001, atol: float = 0.000001, max_steps: int = 10000>
func odeint(y0: f64[?, ?], t0: float, t1: float) => Solve {
    let start: Solve = { t: t0, y: y0, h: (t1 - t0) / 10.0, accepted: 0, rejected: 0 }
    let last = (loop s = start
                while s.t < t1 && s.accepted + s.rejected < max_steps        // [G1]
                do s->attempt<field, t1, rtol, atol>)->last_or<start>        // [G7]
    if last.t < t1 then fail('StepLimit', `stopped at t=${last.t}`)
    return last
}

// ---------- 情形一：小型向量场 ----------

type Theta = { w1: f64[2, 16], b1: f64[16], w2: f64[16, 2], b2: f64[2] }

with <theta: Theta>
func mlp(y: f64[?, ?]) => f64[?, ?] {
    return tanh(y @ theta.w1 + theta.b1) @ theta.w2 + theta.b2               // [G3] [G4]
}

with <theta: Theta, tol: float>
func node_loss(y0: f64[?, ?], target: f64[?, ?]) => (float, Solve) {
    let sol = odeint<mlp<theta>, rtol: tol, atol: tol>(y0, 0.0, 1.0)         // [G5]
    let d = sol.y - target
    return (mean(d * d), sol)
}

func init_theta(key: random::Key) => Theta {
    let (ka, kb) = random::split(key)
    return {
        w1: 0.2 * (ka->random::normal::<float><[2, 16]>),                    // [G4]
        b1: 0.0 * (ka->random::normal::<float><[16]>),
        w2: 0.2 * (kb->random::normal::<float><[16, 2]>),
        b2: 0.0 * (kb->random::normal::<float><[2]>)
    }
}

func train(theta0: Theta, y0: f64[?, ?], target: f64[?, ?], iters: int, tol: float) => Theta sync {
    let step = with_grad(node_loss, has_aux: true)
    let opt = adam(constant(0.02))
    let trained = loop theta = theta0, state = init(opt, theta0) for it in 0 .. iters do {
        let ((loss, sol), g) = step<theta, tol>(y0, target)                  // [G8]
        if it % 20 == 0 then println(`iter ${it} loss ${loss:.6f} accepted ${sol.accepted} rejected ${sol.rejected}`)
        update(opt, theta, g, state)
    }
    let (theta, _) = trained->last
    return theta
}

// ---------- 情形二：dy/dt = -k*y，梯度有解析式 ----------

with <k: float>
func decay(y: f64[?, ?]) => f64[?, ?] {
    return -k * y
}

with <k: float, tol: float>
func decay_loss(y0: f64[?, ?], target: float) => float {
    let sol = odeint<decay<k>, rtol: tol, atol: tol>(y0, 0.0, 1.0)
    let d = sol.y[0, 0] - target
    return d * d
}

func check_decay() sync {
    let k = 0.7
    let c = 0.2
    let y0: f64[1, 1] = [[2.0]]
    let tol = 0.000000001

    let yT = 2.0 * exp(-k)
    // L = (y0 e^{-kT} - c)^2，T = 1
    let exact = 2.0 * (yT - c) * (-yT)

    let auto = grad(decay_loss)<k, tol>(y0, c)
    let eps = 0.00001
    let fd = (decay_loss<k + eps, tol>(y0, c) - decay_loss<k - eps, tol>(y0, c)) / (2.0 * eps)

    println('grad autodiff', auto)
    println('grad exact   ', exact)
    println('grad fdiff   ', fd)
}

// ---------- 入口 ----------

func main() sync {
    check_decay()

    // 目标：带衰减的旋转在 t = 1 的位置
    let y0: f64[4, 2] = [[2.0, 0.0], [0.0, 2.0], [-2.0, 0.0], [0.0, -2.0]]
    let a = exp(-0.1)
    let rot: f64[2, 2] = [[a * cos(1.5), a * sin(1.5)], [-a * sin(1.5), a * cos(1.5)]]
    let target = y0 @ rot

    let theta0 = init_theta(random::key(0))

    // 步数随误差限变化
    loop for tol in [0.001, 0.000001, 0.000000001] do {
        let sol = odeint<mlp<theta0>, rtol: tol, atol: tol>(y0, 0.0, 1.0)
        println('tol', tol, 'accepted', sol.accepted, 'rejected', sol.rejected)
    }

    let theta = train(theta0, y0, target, 200, 0.000001)
    let (final_loss, _) = node_loss<theta, 0.000001>(y0, target)
    println('final loss', final_loss)
}
```

### rl-cartpole/main.cml

```camel
// CartPole：环境与策略都用 Camel 写，REINFORCE + 价值基线。
// 未编译、未运行。标 GAP-n 的地方见 GAPS.md：按想要的写法写，文档没有支持它。

import { vmap } from transforms
import { with_grad, stop_gradient } from autodiff
import { Key, key, split, fold_in, uniform, normal } from random
import { tanh, linear, log_softmax, mean } from tensor
import { sin, cos, sqrt, exp, abs } from math
import { stdev } from statistics
import { stack, flatten, reverse } from array
import optim

// ---------------- 环境 ----------------
// 状态就是观测：[x, x_dot, theta, theta_dot]。状态是值，随机数按键派生。

type State = f32[4]

let MAX_STEPS = 500
let THETA_LIMIT: f32 = 0.20943951      // 12 度
let X_LIMIT: f32 = 2.4

func reset(k: Key) => State {
    return (k->uniform::<f32><[4]> * 0.1 - 0.05) as f32[4]      // GAP-4
}

func physics(s: State, action: int) => State {
    let gravity: f32 = 9.8
    let pole_mass: f32 = 0.1
    let total_mass: f32 = 1.1
    let half_len: f32 = 0.5
    let pole_ml: f32 = 0.05
    let tau: f32 = 0.02

    let force: f32 = if action == 1 then 10.0 else -10.0
    let c = cos(s[2])
    let n = sin(s[2])
    let t = (force + pole_ml * s[3] * s[3] * n) / total_mass
    let th_acc = (gravity * n - c * t) / (half_len * (4.0 / 3.0 - pole_mass * c * c / total_mass))
    let x_acc = t - pole_ml * th_acc * c / total_mass

    return [s[0] + tau * s[1], s[1] + tau * x_acc, s[2] + tau * s[3], s[3] + tau * th_acc]
}

func fallen(s: State) => bool {
    return abs(s[0]) > X_LIMIT || abs(s[2]) > THETA_LIMIT
}

// ---------------- 网络 ----------------

type Mlp = { w1: f32[...], b1: f32[...], w2: f32[...], b2: f32[...] }
type Params = { pi: Mlp, v: Mlp }

func init_mlp(k: Key, inp: int, hidden: int, out: int, out_gain: f32) => Mlp {
    let (k1, k2) = split(k)
    return {
        w1: k1->normal::<f32><[hidden, inp]> * (1.0 / sqrt(f32(inp))),
        b1: k1->fold_in(0)->uniform::<f32><[hidden]> * 0.0,
        w2: k2->normal::<f32><[out, hidden]> * (out_gain / sqrt(f32(hidden))),
        b2: k2->fold_in(0)->uniform::<f32><[out]> * 0.0
    }
}

// 单条观测与一批观测用同一个定义（GAP-3、GAP-4）
func forward(m: Mlp, obs: f32[...]) => f32[...] {
    return obs->linear(m.w1, m.b1)->tanh->linear(m.w2, m.b2)
}

// ---------------- 片段 ----------------

type Step = { obs: State, action: int, reward: f32 }

// 一局：杆倒了或走满 500 步就结束，交出长度随数据而定的 Step[]
with <pi: Mlp>
func episode(k: Key) => Step[] {
    let (k_reset, k_act) = split(k)
    var s = reset(k_reset)
    return loop for t in 0 .. MAX_STEPS while !fallen(s) do {
        let logp = log_softmax(forward(pi, s))
        let u = k_act->fold_in(t)->uniform::<f32>
        let action = if u < exp(logp[1]) then 1 else 0
        let seen = s
        s = physics(s, action)
        { obs: seen, action: action, reward: 1.0 }
    }
}

// ---------------- 学习 ----------------

with <gamma: f32 = 0.99>
func returns_to_go(ep: Step[]) => f32[] {
    return ep->reverse
        ->scan<func (g: f32, st: Step) => f32 { st.reward + gamma * g }, 0.0>
        ->reverse
}

with <p: Params>
func loss(obs: f32[...], actions: int[], returns: f32[]) => f32 {
    let logp = log_softmax(forward(p.pi, obs), 1)
    let chosen = logp->take_along<actions, 1>                    // GAP-6
    let value = forward(p.v, obs)[.., 0]

    let raw = stop_gradient(returns - value)
    let adv = (raw - mean(raw)) / (stdev(raw) + 1e-8)

    let err = value - returns
    return mean(-chosen * adv) + 0.5 * mean(err * err)
}

// ---------------- 训练 ----------------

func main(seed: int, updates: int) sync {
    let n_envs = 16
    let (k_init, k_run) = split(key(seed))
    let (k_pi, k_v) = split(k_init)

    var params: Params = {
        pi: init_mlp(k_pi, 4, 64, 2, 0.01),
        v: init_mlp(k_v, 4, 64, 1, 1.0)
    }
    let opt = optim::adam(optim::constant(0.01))
    var opt_state = optim::init(opt, params)

    // 变换写在循环外
    let rollout = vmap(episode)                                  // GAP-1
    let gradient = with_grad(loss)

    var solved = false
    loop for u in 0 .. updates while !solved do {
        let k_update = k_run->fold_in(u)
        let keys = (0 .. n_envs)->map<func (i: int) { k_update->fold_in(i) }>

        let episodes = rollout<params.pi>(keys)                  // Step[][]，各行长度不同
        let steps = episodes->flatten
        let returns = episodes->map<returns_to_go<0.99>>->flatten

        let obs = steps.obs->stack                               // GAP-7
        let actions = steps.action                               // GAP-7

        let (value, grads) = gradient<params>(obs, actions, returns)
        (params, opt_state) = optim::update(opt, params, grads, opt_state)    // GAP-5

        let mean_return = float(len(steps)) / float(n_envs)      // 每步奖励为 1
        println(`update ${u}  mean_return ${mean_return:.1f}  loss ${value:.4f}`)
        solved = mean_return >= 475.0
    }
}
```

### tool-agent/main.cml

```camel
// A multi-tool research agent with simulated tools and a scripted model.
// NOT compiled and NOT run: written from the reference documentation only.
// Comments marked [Gn] point to items in GAPS.md.

import { sleep, timed, with_timeout } from time      // [G4] with_timeout has no signature
import { ref, get, fetch_add } from state
import { starts_with } from str
import { flat_map } from array

// ---------------------------------------------------------------- types

type Call = enum {
    Search { query: string },
    Read { url: string },
    Calc { a: int, b: int },
}

type Piece = enum {
    Text(string),
    Propose(Call),
    Done,
}

type Observation = {
    call: Call,
    result: string!,
    first_error: string?,     // what was reported to the model before the retry
}

type Outcome = enum {
    Said(string),
    Observed(Observation),
    Finished,
}

type Mirror = { name: string, latency: float }

type Env = {
    mirrors: Mirror[],
    latency: float,           // normal latency of a tool, seconds
    stalled: float,           // latency of a call that hangs
    timeout: float,
    token_gap: float,         // delay between two pieces of the model's stream
    max_rounds: int,
    late_steps: int&,         // how often a tool reached the step after its wait
}

type State = {
    round: int,
    done: bool,
    text: string[],
    history: Observation[],
}

// ---------------------------------------------------------------- tools

// `sync` because the wait (clock) and the count (a reference) are different resources.
func work(env: Env, seconds: float, answer: string) => string! sync {
    sleep(seconds)
    let _ = fetch_add(env.late_steps, 1)
    answer
}

func is_ok(r: string!) => bool {
    match r {
        case error => false
        case _     => true
    }
}

// Both mirrors run; the first successful answer wins and the other is no longer wanted.
// [G2][G3]
func search(env: Env, query: string) => string! {
    let answers = each arrived for m in env.mirrors->stream do
        work(env, m.latency, `${m.name}: results for ${query}`)
    answers->find<is_ok> ?? error('AllMirrorsFailed', query)      // [G10]
}

// `attempt` is data, so that the simulated failures are deterministic.
func read_page(env: Env, url: string, attempt: int) => string! {
    let hangs = url->starts_with<'slow:'> && attempt == 1
    work(env, if hangs then env.stalled else env.latency, `page ${url}`)
}

func calculate(env: Env, a: int, b: int) => string! sync {
    sleep(env.latency)
    if b == 0 then error('BadInput', 'division by zero') else string(a / b)
}

func run_tool(env: Env, call: Call, attempt: int) => string! {
    match call {
        case Call::Search { query } => search(env, query)
        case Call::Read { url }     => read_page(env, url, attempt)
        case Call::Calc { a, b }    => calculate(env, a, b)
    }
}

func attempt_call(env: Env, call: Call, attempt: int) => string! {
    with_timeout<env.timeout>(func () { run_tool(env, call, attempt) })     // [G4]
}

// A failure is a value: record it for the model and retry once.
func perform(env: Env, call: Call) => Observation {
    match attempt_call(env, call, 1) {
        case error e => {
            call: call,
            result: attempt_call(env, call, 2),
            first_error: e.kind,
        }
        case answer => { call: call, result: answer, first_error: null }
    }
}

// ---------------------------------------------------------------- model

func script(turn: int) => Piece[] {
    match turn {
        case 0 => [
            Piece::Text('Let me look this up. '),
            Piece::Propose(Call::Search { query: 'graph languages' }),
            Piece::Propose(Call::Read { url: 'doc:intro' }),
            Piece::Propose(Call::Calc { a: 84, b: 2 }),
        ]
        case 1 => [
            Piece::Text('One page is slow and one sum is wrong. '),
            Piece::Propose(Call::Read { url: 'slow:appendix' }),
            Piece::Propose(Call::Calc { a: 1, b: 0 }),
        ]
        case _ => [Piece::Text('Done.'), Piece::Done]
    }
}

// The stand-in for the language model: a stream whose pieces arrive over time.
// A real model would read `history`; the script only depends on the turn.
func model(env: Env, turn: int, history: Observation[]) => Piece.. {
    loop for p in script(turn)->stream do sync {
        sleep(env.token_gap)
        p
    }
}

// ---------------------------------------------------------------- agent

// Print a piece of text the moment it arrives, and pass every piece on.
func show(p: Piece) => Piece sync {
    match p {
        case Piece::Text(t) => print(t)            // [G11]
        case _              => {}
    }
    p
}

// One consumer of the model's stream: a tool starts as soon as its proposal arrives,
// while later pieces are still coming. Outcomes are ordered by position.   [G2][G7]
func turn_outcomes(env: Env, s: State) => Outcome[] {
    let arriving = loop for p in model(env, s.round, s.history) do show(p)
    let outcomes: Outcome[] = each for p in arriving do match p {
        case Piece::Text(t)    => Outcome::Said(t)
        case Piece::Propose(c) => Outcome::Observed(perform(env, c))
        case Piece::Done       => Outcome::Finished
    }
    outcomes
}

func said(o: Outcome) => string[] {
    match o {
        case Outcome::Said(t) => [t]
        case _                => []
    }
}

func observed(o: Outcome) => Observation[] {
    match o {
        case Outcome::Observed(x) => [x]
        case _                    => []
    }
}

func is_finished(o: Outcome) => bool {
    match o {
        case Outcome::Finished => true
        case _                 => false
    }
}

func step(env: Env, s: State) => State {
    let outcomes = turn_outcomes(env, s)
    {
        round: s.round + 1,
        done: outcomes->any<is_finished>,
        text: concat(s.text, outcomes->flat_map<said>),
        history: concat(s.history, outcomes->flat_map<observed>),
    }
}

func run_agent(env: Env) => State {
    let start: State = { round: 0, done: false, text: [], history: [] }
    (loop s = start while !s.done && s.round < env.max_rounds do step(env, s))->last_or<start>
}

// ---------------------------------------------------------------- checks

// Only effective when called from a `sync` block.   [G9]
func expect(ok: bool, what: string) => void {
    if !ok then fail('AssertionFailed', what)
}

func main() sync {
    let env: Env = {
        mirrors: [{ name: 'east', latency: 2.0 }, { name: 'west', latency: 0.3 }],
        latency: 0.3,
        stalled: 2.0,
        timeout: 0.5,
        token_gap: 0.01,
        max_rounds: 5,
        late_steps: ref(0),
    }

    let (state, seconds) = timed(func () { run_agent(env) })      // [G8]
    println('')

    // Longest call per turn: 0.3, then 0.5 (timeout) + 0.3 (retry). About 1.2 s with the
    // stream. One after another would be about 2.3 s.                       [G1][G2]
    expect(seconds < 1.6, `elapsed ${seconds:.2f} s`)

    // Wait until any call that had not been cancelled would have finished its wait.
    sleep(env.stalled + 0.5)
    // Steps after a wait: west mirror, intro page, retried slow page. Not the east
    // mirror and not the first read of the slow page.                       [G3][G5]
    expect(get(env.late_steps) == 3, `late steps ${get(env.late_steps)}`)

    expect(state.done && state.round == 3, 'the model finished in three turns')
    expect(len(state.history) == 5, 'five tool calls observed')

    let slow = state.history[3]
    expect(slow.first_error == 'Timeout', 'the slow page timed out once')     // [G4]
    expect(is_ok(slow.result), 'the retry of the slow page succeeded')

    let bad = state.history[4]
    expect(bad.first_error == 'BadInput', 'the bad sum was reported')
    match bad.result {
        case error e => expect(e.kind == 'BadInput', e.kind)
        case v       => expect(false, `unexpected answer ${v}`)
    }

    println(state.text->join<''>)
}
```

### prob/prob.cml

```camel
// prob: a small probabilistic programming library. Nothing here has been compiled.
// GAP-n marks refer to GAPS.md.

import { replace, erase, inline, add_param, constant, matches } from graph
import { ref, get, set } from state
import { grad, with_grad } from autodiff
import { tree_map, tree_fold } from tree
import { exp, log, pi } from math
import { seed, rand, randn } from random

export resource prob

export type Normal = { mu: float, sigma: float }

export func log_prob(d: Normal, x: float) => float {
    let u = (x - d.mu) / d.sigma
    return -0.5 * u * u - log(d.sigma) - 0.5 * log(2.0 * pi)
}

// The two operations. Their meaning is supplied by a transform.  (GAP-9)
export func sample(name: string, d: Normal) => float uses [prob, var prob] {
    fail('UnhandledEffect', `sample ${name} ran without a transform`)
}

export func observe(d: Normal, value: float) => void uses var prob {
    fail('UnhandledEffect', 'observe ran without a transform')
}

// Only used to find the sites; the right side repeats the left side.  (GAP-7)
rule sample_site(name: string, d: Normal) { sample(name, d) => sample(name, d) }
rule observe_site(d: Normal, v: float) { observe(d, v) => observe(d, v) }

// ---------------------------------------------------------------- transforms

// (a) run the prior forward; the result is the value drawn at every site.
export func forward::<D>(model: (data: D) => void)
        => ((data: D, rng_seed: int) => Map<string, float>)! {
    // GAP-2: this adds writes of `rng` and of a handle, and removes `prob`.
    let body = edit g from model => ((data: D, trace: Map<string, float>&) => void uses var rng) {
        let trace = add_param::<Map<string, float>&>(g, 'trace')          // GAP-3
        matches<sample_site>(g)->foreach<func (m: Match<sample_site>) {
            let v = inline(m.root, func (name: string, d: Normal,     // GAP-4 (m.root)
                                         t: Map<string, float>&) => float sync {
                let x = d.mu + d.sigma * randn()
                set(t, get(t)->put<name, x>)
                x
            }, m.name, m.d, trace)
            replace(m.root, v)
        }>
        matches<observe_site>(g)->foreach<func (m: Match<observe_site>) { erase(m.root) }>
    }!
    return func (data: D, rng_seed: int) => Map<string, float> sync {
        seed(rng_seed)
        let trace = ref([] as Map<string, float>)
        body(data, trace)
        get(trace)
    }
}

// (b) the log joint density of the model, given one value per sample site.
// Z is a struct with one float field per site, named like the site.
export func log_density::<Z, D>(model: (data: D) => void)
        => ((z: Z, data: D) => float)! {
    let body = edit g from model => ((data: D, z: Z, lp: float&) => void) {   // GAP-2
        let z = add_param::<Z>(g, 'z')                                        // GAP-3
        let lp = add_param::<float&>(g, 'lp')
        matches<sample_site>(g)->foreach<func (m: Match<sample_site>) {
            let key = constant::<string>(m.name)
                ?? fail('DynamicSiteName', 'site names must be constants')
            let v = inline(m.root, func (d: Normal, z: Z, lp: float&) => float sync {
                let x = z.[key]                                               // GAP-5
                set(lp, get(lp) + log_prob(d, x))
                x
            }, m.d, z, lp)
            replace(m.root, v)
        }>
        matches<observe_site>(g)->foreach<func (m: Match<observe_site>) {
            let done = inline(m.root, func (d: Normal, x: float, lp: float&) => void {
                set(lp, get(lp) + log_prob(d, x))
            }, m.d, m.v, lp)
            replace(m.root, done)
        }>
    }!
    return func (z: Z, data: D) => float {
        let lp = ref(0.0)
        body(data, z, lp)
        get(lp)
    }
}

// (c) fix the named sample sites to data: sample becomes observe.
export func condition::<D>(model: (data: D) => void, values: Map<string, float>)
        => ((data: D) => void)! {
    return edit g from model {
        matches<sample_site>(g)->foreach<func (m: Match<sample_site>) {
            // `values` is captured by a function spliced into the model.  (GAP-6)
            let v = inline(m.root, func (name: string, d: Normal) => float {
                match values[name] {
                    case null => sample(name, d)
                    case x => { observe(d, x); x }
                }
            }, m.name, m.d)
            replace(m.root, v)
        }>
    }
}

// ---------------------------------------------------------------- inference

// Hamiltonian Monte Carlo with leapfrog, identity mass matrix.
with <step: float, leapfrog: int, samples: int, warmup: int, rng_seed: int = 0>
export func hmc::<Z>(logp: (z: Z) => float, init: Z) => Z[] sync {
    let vg = with_grad(func <z: Z>() => float { logp(z) })
    seed(rng_seed)
    let chain = loop q = init for i in 0 .. warmup + samples do sync {
        let p0 = tree_map<func (x: float) => float { randn() }>(q)            // GAP-10
        let start = vg<q>()
        // one leapfrog step carries (position, momentum, (logp, gradient))
        let path = loop s = (q, p0, start) for j in 0 .. leapfrog do {
            let (x, p, here) = s
            let half = tree_map<func (p: float, g: float) => float { p + 0.5 * step * g }>(p, here.1)
            let x1 = tree_map<func (x: float, p: float) => float { x + step * p }>(x, half)
            let there = vg<x1>()
            let p1 = tree_map<func (p: float, g: float) => float { p + 0.5 * step * g }>(half, there.1)
            (x1, p1, there)
        }
        let (q1, p1, end) = path->last
        let h0 = -start.0 + kinetic(p0)
        let h1 = -end.0 + kinetic(p1)
        if log(rand()) < h0 - h1 then q1 else q
    }
    return chain->drop<warmup>
}

func kinetic::<Z>(p: Z) => float {
    return 0.5 * tree_fold<func (acc: float, x: float) => float { acc + x * x }>(p, 0.0)
}

// Variational inference, mean-field Gaussian, reparameterised gradient.
export type Guide<Z> = { mu: Z, log_sd: Z }

with <steps: int, draws: int, rate: float, rng_seed: int = 0>
export func vi::<Z>(logp: (z: Z) => float, init: Z) => Guide<Z> sync {
    // ELBO at one noise draw; the entropy is sum(log_sd) up to a constant.
    let gradient = grad(func <phi: Guide<Z>>(eps: Z) => float {
        let z = tree_map<func (m: float, s: float, e: float) => float { m + exp(s) * e }>(
            phi.mu, phi.log_sd, eps)
        logp(z) + tree_fold<func (acc: float, s: float) => float { acc + s }>(phi.log_sd, 0.0)
    })
    seed(rng_seed)
    let zeros = tree_map<func (x: float) => float { 0.0 }>(init)
    let path = loop phi: Guide<Z> = { mu: init, log_sd: zeros } for i in 0 .. steps do sync {
        let lr = rate / (1.0 + (i as float) / 500.0)
        // sum of the gradients over `draws` noise samples
        let total = loop acc = { mu: zeros, log_sd: zeros } for k in 0 .. draws do sync {
            let eps = tree_map<func (x: float) => float { randn() }>(init)
            tree_map<func (a: float, g: float) => float { a + g }>(acc, gradient<phi>(eps))
        }
        tree_map<func (v: float, g: float) => float { v + lr * g / (draws as float) }>(
            phi, total->last)
    }
    return path->last
}
```

### prob/main.cml

```camel
// Bayesian linear regression with known noise. Nothing here has been compiled.

import { Normal, sample, observe, forward, log_density, condition, hmc, vi } from prob
import { exp, sqrt } from math
import { mean } from array

type Data = { xs: float[], ys: float[], sigma: float }
type Latents = { w0: float, w1: float }

// The user's model: w0, w1 ~ N(0, 1); y_i ~ N(w0 + w1 x_i, sigma).
func regression(data: Data) => void {
    let w0 = sample('w0', { mu: 0.0, sigma: 1.0 } as Normal)
    let w1 = sample('w1', { mu: 0.0, sigma: 1.0 } as Normal)
    loop for (x, y) in (data.xs, data.ys) do
        observe({ mu: w0 + w1 * x, sigma: data.sigma } as Normal, y)
}

// Closed form: precision = I + X'X / s^2, mean = cov X'y / s^2.
// Returns (mean, marginal sd, sd of the best mean-field Gaussian).
func exact(d: Data) => (Latents, Latents, Latents) {
    let s2 = d.sigma * d.sigma
    let n = len(d.xs) as float
    let sx = d.xs->fold<func (a: float, x: float) => float { a + x }, 0.0>
    let sxx = d.xs->fold<func (a: float, x: float) => float { a + x * x }, 0.0>
    let sy = d.ys->fold<func (a: float, y: float) => float { a + y }, 0.0>
    let sxy = [x * y for (x, y) in (d.xs, d.ys)]->fold<func (a: float, v: float) => float { a + v }, 0.0>
    let a = 1.0 + n / s2
    let b = sx / s2
    let c = 1.0 + sxx / s2
    let det = a * c - b * b
    let m = { w0: (c * sy - b * sxy) / s2 / det, w1: (a * sxy - b * sy) / s2 / det }
    let sd = { w0: sqrt(c / det), w1: sqrt(a / det) }
    let sd_mf = { w0: sqrt(1.0 / a), w1: sqrt(1.0 / c) }
    return (m, sd, sd_mf)
}

func summary(xs: float[]) => (float, float) {
    let m = mean(xs)
    return (m, sqrt(mean([(x - m) * (x - m) for x in xs])))
}

func main() sync {
    let data = {
        xs: [-2.0, -1.0, 0.0, 1.0, 2.0],
        ys: [-0.9, -0.1, 0.6, 1.3, 2.1],
        sigma: 0.5,
    }

    // prior draw
    let prior = forward(regression)!
    println(`prior draw: ${prior(data, 1)}`)

    // log density, used by both inference methods
    let lp = log_density::<Latents, Data>(regression)!
    let target = func (z: Latents) => float { lp(z, data) }
    let init = { w0: 0.0, w1: 0.0 }

    let (m, sd, sd_mf) = exact(data)
    println(`exact: mean ${m}, sd ${sd}, mean-field sd ${sd_mf}`)

    let draws = hmc<step: 0.05, leapfrog: 20, samples: 4000, warmup: 500>(target, init)
    println(`hmc w0 (mean, sd): ${summary([z.w0 for z in draws])}`)
    println(`hmc w1 (mean, sd): ${summary([z.w1 for z in draws])}`)

    let q = vi<steps: 3000, draws: 8, rate: 0.01>(target, init)
    println(`vi mean: ${q.mu}`)
    println(`vi sd: ${{ w0: exp(q.log_sd.w0), w1: exp(q.log_sd.w1) }}`)

    // conditioning a latent: with w1 fixed, only w0 is left to infer
    let pinned = condition(regression, [('w1', 0.7)] as Map<string, float>)!
    let lp0 = log_density::<{ w0: float }, Data>(pinned)!
    let draws0 = hmc<step: 0.05, leapfrog: 20, samples: 4000, warmup: 500>(
        func (z: { w0: float }) => float { lp0(z, data) }, { w0: 0.0 })
    println(`hmc w0 | w1 = 0.7 (mean, sd): ${summary([z.w0 for z in draws0])}`)
}
```
