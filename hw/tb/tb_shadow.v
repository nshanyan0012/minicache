// Full shadow-selector unit (LRU + Random + BRRIP, 8-bit partial tags) against
// the C++ ShadowSelectorPolicy on a 1-set, 8-way cache: checks every victim and
// the selected policy after every access.
`timescale 1ns/1ps
module tb_shadow;
    parameter VECTORS = "vectors.txt";
    parameter DELAY = 0;
    reg clk = 0, rst = 1;
    reg [1:0] op; reg [2:0] way, exp_victim; reg [7:0] tag; reg [1:0] exp_sel;
    reg [23:0] s_lru; reg [15:0] s_rrip;
    reg [63:0] t_lru, t_rnd, t_rrp; reg [7:0] v_lru, v_rnd, v_rrp;
    reg [23:0] sh_lru; reg [15:0] sh_rrip;
    wire [23:0] n_lru, nsh_lru; wire [15:0] n_rrip, nsh_rrip; wire [2:0] victim;
    wire [63:0] nt_lru, nt_rnd, nt_rrp; wire [7:0] nv_lru, nv_rnd, nv_rrp; wire [1:0] selected;
    unit_shadow3 #(8, DELAY) dut(clk, rst, s_lru, s_rrip, op, way, n_lru, n_rrip, victim,
        1'b1, tag, t_lru, v_lru, sh_lru, t_rnd, v_rnd, t_rrp, v_rrp, sh_rrip,
        nt_lru, nv_lru, nsh_lru, nt_rnd, nv_rnd, nt_rrp, nv_rrp, nsh_rrip, selected);
    always #5 clk = ~clk;
    integer fd, r, i, n = 0, ev = 0, es = 0, changes = 0;
    reg [1:0] last = 0;
    initial begin
        for (i = 0; i < 8; i = i + 1) begin s_lru[3*i +: 3] = i; sh_lru[3*i +: 3] = i; end
        s_rrip = 16'hffff; sh_rrip = 16'hffff;
        t_lru = 0; t_rnd = 0; t_rrp = 0; v_lru = 0; v_rnd = 0; v_rrp = 0;
        op = 0; way = 0; tag = 0;
        @(posedge clk); #1 rst = 0;
        fd = $fopen(VECTORS, "r");
        while (!$feof(fd)) begin
            r = $fscanf(fd, "%h %h %h %h %h\n", op, way, tag, exp_victim, exp_sel);
            if (r == 5) begin
                #1;
                if (op == 2'd3 && victim !== exp_victim) begin
                    ev = ev + 1;
                    if (ev < 10) $display("VICTIM MISMATCH at %0d: %0d vs C++ %0d (sel %0d)", n, victim, exp_victim, dut.sel);
                end
                @(posedge clk);
                s_lru <= n_lru; s_rrip <= n_rrip; sh_lru <= nsh_lru; sh_rrip <= nsh_rrip;
                t_lru <= nt_lru; t_rnd <= nt_rnd; t_rrp <= nt_rrp;
                v_lru <= nv_lru; v_rnd <= nv_rnd; v_rrp <= nv_rrp;
                #1;
                if (selected !== exp_sel) begin
                    es = es + 1;
                    if (es < 10) $display("SELECT MISMATCH at %0d: %0d vs C++ %0d", n, selected, exp_sel);
                end
                if (selected != last) changes = changes + 1;
                last = selected;
                n = n + 1;
            end
        end
        $display("shadow unit DELAY=%0d: %0d accesses, %0d selection changes, %0d victim and %0d selection mismatches",
                 DELAY, n, changes, ev, es);
        $finish;
    end
endmodule
