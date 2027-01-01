<CsoundSynthesizer>
<CsOptions>
-d
-+rtmidi=null
-M0
</CsOptions>
<CsInstruments>
sr = 44100
ksmps = 64
nchnls = 1
nchnls_i = 1
0dbfs = 1
massign 0, 1
maxalloc 1, 16        ; instr 1: max 16 voices

giSine ftgen 0, 0, 16384, 10, 1

instr 1
  icps   cpsmidi
  ivel   veloc 0, 1

  ; one envelope for amplitude and mod depth: A, D, S, R
  aenv   madsr 0.005, 0.8, 0.3, 0.4

  ; mod depth in cycles: cubic curve, soft is mellow, hard is bright
  idepth = 0.02 + 0.9 * ivel * ivel * ivel

  ; modulator at the note pitch, slightly detuned for movement
  amod   oscili idepth, icps + 0.7
  aphs   phasor icps
  asig   tablei aphs + amod * aenv, giSine, 1, 0, 1

  out    asig * aenv * (0.2 + 0.3 * ivel)
endin

</CsInstruments>
<CsScore>
f 0 3600
</CsScore>
</CsoundSynthesizer>
