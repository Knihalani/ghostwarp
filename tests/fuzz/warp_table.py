"""Operations between the threads of a warp or block, for the table of opcodes.py: what one thread gets depends on what the others bring.

A result is a function (me, inputs, taking_part) -> bits: `me` and the members of `taking_part` are positions in the warp or block, and inputs[k][i] is what
thread i has in source k. None: the manual leaves it open."""
from functools import reduce

ALL = 0xFFFFFFFF


def mask_of(lanes):
    return sum(1 << i for i in lanes)


def signed32(v):
    return v - (1 << 32) if v >> 31 else v


def shuffle_source(mode, me, second, third):
    """(lane, valid) as in the pseudo-code of shfl.sync in the manual. third: clamp in bits 0-4, segment mask in bits 8-12."""
    second, clamp, segment = second & 31, third & 31, third >> 8 & 31
    limit, first = me & segment | clamp & ~segment, me & segment
    lane = {"up": me - second, "down": me + second, "bfly": me ^ second, "idx": first | second & ~segment & 31}[mode]
    valid = lane >= limit if mode == "up" else lane <= limit
    return (lane, True) if valid else (me, False)


def shuffle(mode, want_flag):
    def result(me, inputs, taking_part):
        lane, valid = shuffle_source(mode, me, inputs[1][me], inputs[2][me])
        return (7 if valid else 9) if want_flag else inputs[0][lane]
    return result


def warp_operations(op):
    """The function `op` adds a variant to the table. {mask} stands for the lanes that take part."""
    def add(text, dest, sources, result, forms=("whole", "split")):
        op("warp", text, dest, sources, result, forms)

    for mode in ("up", "down", "bfly", "idx"):
        sources = ["u32", "index32" if mode == "idx" else "distance32", "clamp32"]
        add(f"shfl.sync.{mode}.b32 {{d}}|%p1, {{0}}, {{1}}, {{2}}, {{mask}}", "u32", sources, shuffle(mode, False))
        add(f"shfl.sync.{mode}.b32 %r11|%p1, {{0}}, {{1}}, {{2}}, {{mask}}; selp.b32 {{d}}, 7, 9, %p1", "u32", sources, shuffle(mode, True))

    votes = {"all": lambda flags: all(flags), "any": lambda flags: any(flags), "uni": lambda flags: len(set(flags)) == 1}
    for mode, holds in votes.items():
        add(f"setp.ne.u32 %p1, {{0}}, 0; vote.sync.{mode}.pred %p2, %p1, {{mask}}; selp.b32 {{d}}, 7, 9, %p2", "u32", ["flag32"],
            lambda me, x, who, holds=holds: 7 if holds([x[0][i] != 0 for i in who]) else 9)
    add("setp.ne.u32 %p1, {0}, 0; vote.sync.any.pred %p2, !%p1, {mask}; selp.b32 {d}, 7, 9, %p2", "u32", ["flag32"], lambda me, x, who: 7 if any(x[0][i] == 0 for i in who) else 9)
    add("setp.ne.u32 %p1, {0}, 0; vote.sync.ballot.b32 {d}, %p1, {mask}", "u32", ["flag32"], lambda me, x, who: mask_of(i for i in who if x[0][i]))

    for w in (32, 64):
        source = [f"few{w}"]
        same = lambda me, x, who: mask_of(i for i in who if x[0][i] == x[0][me])
        everyone = lambda x, who: len({x[0][i] for i in who}) == 1
        add(f"match.sync.any.b{w} {{d}}, {{0}}, {{mask}}", "u32", source, same)
        add(f"match.sync.all.b{w} {{d}}|%p1, {{0}}, {{mask}}", "u32", source, lambda me, x, who: mask_of(who) if everyone(x, who) else 0)
        add(f"match.sync.all.b{w} %r11|%p1, {{0}}, {{mask}}; selp.b32 {{d}}, 7, 9, %p1", "u32", source, lambda me, x, who: 7 if everyone(x, who) else 9)

    def reduction(name, t, function):
        add(f"redux.sync.{name}.{t} {{d}}, {{0}}, {{mask}}", "u32", ["u32"], lambda me, x, who: reduce(function, [x[0][i] for i in who]) & ALL)
    for t, key in (("u32", None), ("s32", signed32)):
        reduction("add", t, lambda a, b: a + b)
        reduction("min", t, lambda a, b, key=key: min(a, b, key=key))
        reduction("max", t, lambda a, b, key=key: max(a, b, key=key))
    reduction("and", "b32", lambda a, b: a & b)
    reduction("or", "b32", lambda a, b: a | b)
    reduction("xor", "b32", lambda a, b: a ^ b)
    # What a lane has written before the barrier of its warp, its neighbours read behind it. %d11: a slot in shared memory that belongs to the thread.
    add("st.shared.b32 [%d11], {0}; bar.warp.sync {mask}; xor.b32 %r11, %r10, 2; mul.wide.u32 %d10, %r11, 8; mov.u64 %d9, words; add.s64 %d10, %d10, %d9; ld.shared.b32 {d}, [%d10]",
        "u32", ["u32"], lambda me, x, who: x[0][me ^ 2] if me ^ 2 in who else None)


def column(t, n, scope, rng):
    """What each of n threads has in a source of type t. In many warps or blocks all have the same, or all but one."""
    def pick():
        if t == "flag32":
            return rng.choice([0, 0, 1, 256])
        if t == "few32":
            return rng.choice([0, 5, 0x80000005])
        if t == "few64":
            return rng.choice([5, 1 << 32 | 5, 1 << 63 | 5])
        if t in ("distance32", "index32"):
            return rng.randrange(32) if rng.random() < .9 else rng.getrandbits(32)
        if t == "clamp32":
            size = 1 << rng.randrange(6)
            return (32 - size) << 8 | rng.choice([0, size - 1, 31, rng.randrange(32)])
        return rng.getrandbits(rng.choice([4, 32]))
    values = []
    for _ in range(0, n, scope):
        style = rng.choice(["same", "one", "random"])
        group = [pick() for _ in range(scope)] if style == "random" else [pick()] * scope
        if style == "one":
            group[rng.randrange(scope)] = pick()
        values += group
    return values[:n]


def keep_to(taking_part_of, columns, kind, rng):
    """Changes the operands of shuffles where a lane would read from one that does not take part: that is undefined. taking_part_of: thread -> its fellows."""
    modes = ["idx"] if kind == "index32" else ["up", "down", "bfly"]
    _, seconds, thirds = columns
    for i in range(len(seconds)):
        me, fellows = i % 32, taking_part_of(i)
        tries = 0
        while not all(shuffle_source(mode, me, seconds[i], thirds[i])[0] in fellows for mode in modes):
            tries += 1
            seconds[i] = (me if kind == "index32" else 0) if tries > 20 else column(kind, 1, 1, rng)[0]


def block_operations(op):
    def add(text, sources, result):
        op("block", text, "u32", sources, result, ("whole",))
    flag = "setp.ne.u32 %p1, {0}, 0; "
    add(flag + "bar.red.popc.u32 {d}, 0, %p1", ["flag32"], lambda me, x, who: sum(x[0][i] != 0 for i in who))
    add(flag + "bar.red.popc.u32 {d}, 0, !%p1", ["flag32"], lambda me, x, who: sum(x[0][i] == 0 for i in who))
    add(flag + "bar.red.and.pred %p2, 0, %p1; selp.b32 {d}, 7, 9, %p2", ["flag32"], lambda me, x, who: 7 if all(x[0][i] for i in who) else 9)
    add(flag + "bar.red.or.pred %p2, 0, %p1; selp.b32 {d}, 7, 9, %p2", ["flag32"], lambda me, x, who: 7 if any(x[0][i] for i in who) else 9)
    add("st.shared.b32 [%d11], {0}; bar.sync 0; xor.b32 %r11, %r10, 1; mul.wide.u32 %d10, %r11, 8; mov.u64 %d9, words; add.s64 %d10, %d10, %d9; ld.shared.b32 {d}, [%d10]; bar.sync 0",
        ["u32"], lambda me, x, who: x[0][me ^ 1])


def split(text, label):
    """The even and the odd lanes run the operation in two branches, each half among itself."""
    return (f"and.b32 %r12, %r10, 1; setp.eq.u32 %p0, %r12, 1; @%p0 bra Odd{label}; {text.replace('{mask}', str(0x55555555))}; bra Join{label}; "
            f"Odd{label}: {text.replace('{mask}', str(0xAAAAAAAA))}; Join{label}: mov.u32 %r12, 0")
