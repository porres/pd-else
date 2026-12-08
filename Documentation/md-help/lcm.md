---
title: lcm

description: least common multiple

categories:
- object

pdcategory: ELSE, Data Math

arguments:
- description: right inlet value
  type: float
  default: 1

inlets:
  1st:
  - type: bang
    description: recompute using the stored operands
  - type: float
    description: set number 1 and output value
  - type: list
    description: sets a list of numbers and output value
  2nd:
  - type: float
    description: set number 2

outlets:
  1st:
  - type: float
    description: lcm of two or more floats

draft: false
---

[lcm] returns the least common multiple of two or more numbers. Floats are truncated to integers. Negative values are accepted, "0" is treated as "1". It has two inlets for setting two floats, but a list input to the left sets 2 or more floats to get their lcm.

A list of three or more stores its LCM as the right operand and its last number as the left operand. A bang repeats that result until an operand changes. For example, after the list 3 5 7, a bang outputs 105. Setting the right inlet to 4 makes the next bang output 28.
