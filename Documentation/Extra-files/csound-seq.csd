<CsoundSynthesizer>
<CsOptions>
-d
</CsOptions>
<CsInstruments>

sr = 44100
ksmps = 64
nchnls = 2
nchnls_i = 0
0dbfs = 1

gaL init 0
gaR init 0
gkLfo init 0

instr 1 ; detuned saw stack -> resonant LPF, LFO-swept cutoff
    ifreq = p4
    iamp = p5
    ; curved 15ms attack, decay to 25% by ~135ms, fade to silence
    kamp expseg 0.001, 0.015, iamp, 0.12, iamp * 0.25, p3 - 0.135, 0.001

    ; filter attack: cutoff starts at 25%, opens over 40ms
    kFEnv linseg 0.25, 0.04, 1.0

    a1 vco2 kamp, ifreq
    a2 vco2 kamp * 0.85, ifreq * 1.006
    a3 vco2 kamp * 0.75, ifreq * 0.994
    a4 vco2 kamp * 0.65, ifreq * 1.013
    a5 vco2 kamp * 0.55, ifreq * 0.988
    asig = (a1 + a2 + a3 + a4 + a5) * 0.5

    kLfo = gkLfo * 0.5 + 0.5
    kMin = ifreq * 2
    kMax = ifreq * 14
    kCut = kMin + kLfo * (kMax - kMin)
    kCut = kCut * kFEnv
    kCut = max(kCut, 100)
    kCut = min(kCut, 9000)

    afilt moogladder asig, kCut, 0.7

    gaL = gaL + afilt * 0.9
    gaR = gaR + afilt * 1.0
endin

instr 2 ; reverb master
    aFvL, aFvR freeverb gaL, gaR, 0.7, 0.55
    aOutL = gaL + aFvL * 0.15
    aOutR = gaR + aFvR * 0.15
    kMaster = 18
    aOutL = aOutL * kMaster
    aOutR = aOutR * kMaster
    aLimL limit aOutL, -0.98, 0.98
    aLimR limit aOutR, -0.98, 0.98
    out aLimL, aLimR
    gaL = 0
    gaR = 0
endin

instr 100 ; global LFO
    gkLfo oscili 1, 3, 1
endin

</CsInstruments>
<CsScore>

i 2 0 4.0
i 100 0 4.0

i 1 0.00 0.30 110.00 0.24
i 1 0.18 0.30 130.81 0.22
i 1 0.36 0.30 164.81 0.23
i 1 0.54 0.30 196.00 0.24
i 1 0.72 0.30 220.00 0.26
i 1 0.90 0.30 196.00 0.22
i 1 1.08 0.30 164.81 0.22
i 1 1.26 0.30 146.83 0.22
i 1 1.44 0.30 130.81 0.24
i 1 1.62 0.30 146.83 0.22
i 1 1.80 0.30 164.81 0.23
i 1 1.98 0.30 196.00 0.24
i 1 2.16 0.30 220.00 0.26
i 1 2.34 0.34 261.63 0.25
i 1 2.52 0.34 220.00 0.23
i 1 2.70 0.40 196.00 0.24

e 4.0

</CsScore>
</CsoundSynthesizer>
