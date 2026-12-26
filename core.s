.globl _fill, _verify, _crunch, _tone
.p2align 2
_fill:
    add x4, x2, x3
    stp x2, x4, [x0], #16
    add x2, x4, x3
    subs x1, x1, #16
    b.ne _fill
    ret
_verify:
    mov x7, #0
1:  ldp x4, x5, [x0], #16
    cmp x4, x2
    cinc x7, x7, ne
    add x2, x2, x3
    cmp x5, x2
    cinc x7, x7, ne
    add x2, x2, x3
    subs x1, x1, #16
    b.ne 1b
    mov x0, x7
    ret
_crunch:
    dup v0.2d, x0
    mov v1.16b, v0.16b
    fmov v2.2d, #0.25
    fmov v3.2d, #1.0
    fmov v4.2d, #3.875
1:  aese v0.16b, v1.16b
    aesmc v0.16b, v0.16b
    fsub v5.2d, v3.2d, v2.2d
    fmul v2.2d, v2.2d, v5.2d
    fmul v2.2d, v2.2d, v4.2d
    madd x0, x0, x2, x1
    subs x1, x1, #1
    b.ne 1b
    eor v0.16b, v0.16b, v2.16b
    umov x3, v0.d[0]
    umov x4, v0.d[1]
    eor x0, x0, x3
    add x0, x0, x4
    ret
_tone:
    fmov d4, xzr
1:  fmul d5, d1, d2
    fmul d6, d1, d3
    fcvt s5, d5
    fcvt s6, d6
    stp s5, s6, [x0], #8
    fnmsub d7, d1, d0, d4
    fmov d4, d1
    fmov d1, d7
    subs x1, x1, #1
    b.ne 1b
    ret
