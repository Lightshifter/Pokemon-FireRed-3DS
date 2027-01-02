.section .text.ledpad,"ax"
.global ledpad_keep
ledpad_keep:
.balign 4
.rept 1018
.short 0x46c0
.endr
