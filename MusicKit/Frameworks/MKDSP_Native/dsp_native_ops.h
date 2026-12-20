/*
  dsp_native_ops.h
  Defined In: The MusicKit

  Description:
    The "instruction set" of the native synthesis engine (see dsp_native.c).

    Each entry is one unit generator from Motorola56K/dsp/ugsrc. Where dspwrap
    used to wrap assembled DSP56001 code, Utilities/nativewrap wraps a single
    24 bit opcode word:

        bits 23-20   0xE
        bits 19-16   length in P memory words, including the opcode
        bits 15-8    kernel number, from the table below
        bits 7-0     memory spaces, one bit per (dspace) argument of the macro,
                     first argument in bit 0; 0 = X, 1 = Y

    The length is more than one only for the input and output unit generators,
    whose -init pokes system addresses into their own program. It must leave
    room for those pokes.

    nativewrap.py reads this table, so keep one NATIVE_OP per line.
*/
#ifndef __MK_dsp_native_ops_H___
#define __MK_dsp_native_ops_H___

#define NATIVE_OPCODE(_len, _kernel, _spaces) \
    (0xE00000 | ((_len) << 16) | ((_kernel) << 8) | (_spaces))
#define NATIVE_IS_OPCODE(_w)  (((_w) & 0xF00000) == 0xE00000)
#define NATIVE_LENGTH(_w)     (((_w) >> 16) & 0xF)
#define NATIVE_KERNEL(_w)     (((_w) >> 8) & 0xFF)
#define NATIVE_SPACES(_w)     ((_w) & 0xFF)

/*        number, macro name, length */
#define NATIVE_OPS \
NATIVE_OP( 1, add2,      1) \
NATIVE_OP( 2, allpass1,  1) \
NATIVE_OP( 3, asymp,     1) \
NATIVE_OP( 4, asympenv,  1) \
NATIVE_OP( 5, biquad,    1) \
NATIVE_OP( 6, constant,  1) \
NATIVE_OP( 7, delay,     1) \
NATIVE_OP( 8, delaym,    1) \
NATIVE_OP( 9, delayqp,   1) \
NATIVE_OP(10, dswitch,   1) \
NATIVE_OP(11, dswitcht,  1) \
NATIVE_OP(12, envFollow, 1) \
NATIVE_OP(13, in1a,      9) \
NATIVE_OP(14, in1b,      9) \
NATIVE_OP(15, in1qp,     9) \
NATIVE_OP(16, interp,    1) \
NATIVE_OP(17, mul1add2,  1) \
NATIVE_OP(18, mul2,      1) \
NATIVE_OP(19, onepole,   1) \
NATIVE_OP(20, onezero,   1) \
NATIVE_OP(21, oscg,      1) \
NATIVE_OP(22, oscgaf,    1) \
NATIVE_OP(23, oscgafi,   1) \
NATIVE_OP(24, out1a,     9) \
NATIVE_OP(25, out1b,     9) \
NATIVE_OP(26, out1n,     9) \
NATIVE_OP(27, out2sum,   9) \
NATIVE_OP(28, scale,     1) \
NATIVE_OP(29, scl1add2,  1) \
NATIVE_OP(30, scl2add2,  1) \
NATIVE_OP(31, snoise,    1) \
NATIVE_OP(32, tablooki,  1) \
NATIVE_OP(33, unoise,    1)

#endif
