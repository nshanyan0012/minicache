// Replays C++-generated vectors on one policy core and checks every victim.
// KIND: 0 lru, 1 plru, 2 fifo, 3 random, 4 srrip, 5 brrip
`timescale 1ns/1ps
module tb_policy;
    parameter KIND = 0;
    parameter WAYS = 8;
    parameter W = 3;
    parameter VECTORS = "vectors.txt";

    reg clk = 0, rst = 1;
    reg [1:0] op;
    reg [W-1:0] way, expected;

    // per-set state registers (in a real cache: one RAM word per set)
    reg  [WAYS*W-1:0] s_lru;  wire [WAYS*W-1:0] n_lru;  wire [W-1:0] v_lru;
    reg  [WAYS-2:0]   s_plru; wire [WAYS-2:0]   n_plru; wire [W-1:0] v_plru;
    reg  [W-1:0]      s_fifo; wire [W-1:0]      n_fifo; wire [W-1:0] v_fifo;
    reg  [2*WAYS-1:0] s_rrip; wire [2*WAYS-1:0] n_rrip; wire [W-1:0] v_rrip;
    wire [W-1:0] v_rand;
    wire [1:0] ins_bimodal;
    wire [1:0] insert = (KIND == 5) ? ins_bimodal : 2'd2;

    lru_core  #(WAYS, W) u_lru (s_lru, op, way, n_lru, v_lru);
    plru_core #(WAYS, W) u_plru(s_plru, op, way, n_plru, v_plru);
    fifo_core #(WAYS, W) u_fifo(s_fifo, op, way, n_fifo, v_fifo);
    rrip_core #(WAYS, W) u_rrip(s_rrip, op, way, insert, n_rrip, v_rrip);
    lfsr16    #(W)       u_rand(clk, rst, op == 2'd3, v_rand);
    bimodal_insert       u_bim (clk, rst, op[1], ins_bimodal);

    wire [W-1:0] victim = KIND == 0 ? v_lru : KIND == 1 ? v_plru : KIND == 2 ? v_fifo :
                          KIND == 3 ? v_rand : v_rrip;

    integer fd, r, i, n = 0, errors = 0;
    always #5 clk = ~clk;

    initial begin
        for (i = 0; i < WAYS; i = i + 1) s_lru[i*W +: W] = i;  // any permutation
        s_plru = 0; s_fifo = 0; s_rrip = {2*WAYS{1'b1}};       // RRPV 3 = empty
        op = 0; way = 0;
        @(posedge clk); #1 rst = 0;
        fd = $fopen(VECTORS, "r");
        if (fd == 0) begin $display("cannot open %s", VECTORS); $finish; end
        while (!$feof(fd)) begin
            r = $fscanf(fd, "%h %h %h\n", op, way, expected);
            if (r == 3) begin
                #1;
                if (op == 2'd3 && victim !== expected) begin
                    errors = errors + 1;
                    if (errors < 10) $display("MISMATCH at %0d: victim %0d, C++ %0d", n, victim, expected);
                end
                if (op == 2'd3) way = victim;
                @(posedge clk);
                s_lru <= n_lru; s_plru <= n_plru; s_fifo <= n_fifo; s_rrip <= n_rrip;
                #1 n = n + 1;
            end
        end
        $display("KIND=%0d WAYS=%0d: %0d operations, %0d mismatches", KIND, WAYS, n, errors);
        $finish;
    end
endmodule
