    .text
    .align 4
    .global mvk_pie_fill
    .type mvk_pie_fill,@function
mvk_pie_fill:
    entry a1, 16
    beqz a4, 2f
    ee.vld.128.ip q0, a3, 0
1:
    ee.vst.128.ip q0, a2, 16
    addi a4, a4, -1
    bnez a4, 1b
2:
    retw.n
    .size mvk_pie_fill, .-mvk_pie_fill
    .align 4
    .global mvk_pie_swap
    .type mvk_pie_swap,@function
mvk_pie_swap:
    entry a1, 16
    beqz a4, 2f
1:
    ee.vld.128.ip q0, a3, 16
    ee.vld.128.ip q1, a3, 16
    ee.vunzip.8 q0, q1
    ee.vzip.8 q1, q0
    ee.vst.128.ip q1, a2, 16
    ee.vst.128.ip q0, a2, 16
    addi a4, a4, -1
    bnez a4, 1b
2:
    retw.n
    .size mvk_pie_swap, .-mvk_pie_swap
    .align 4
    .global mvk_pie_edge_row
    .type mvk_pie_edge_row,@function
mvk_pie_edge_row:
    entry a1, 16
    beqz a4, 2f
    ee.vld.128.ip q0, a3, 16
    ee.vld.128.ip q1, a3, 16
1:
    ee.vst.128.ip q0, a2, 16
    ee.vadds.s32 q0, q0, q1
    addi a4, a4, -1
    bnez a4, 1b
2:
    retw.n
    .size mvk_pie_edge_row, .-mvk_pie_edge_row
