// Replays C++ MissSelector vectors on miss_selector.v and checks `selected`.
`timescale 1ns/1ps
module tb_selector;
    parameter N = 3;
    parameter SW = 2;
    parameter VECTORS = "vectors.txt";
    reg clk = 0, rst = 1, valid = 0;
    reg [N-1:0] miss;
    reg [SW-1:0] expected;
    wire [SW-1:0] selected;
    wire [SW-1:0] next_selected;
    miss_selector #(N, SW) dut(clk, rst, valid, miss, selected, next_selected);
    always #5 clk = ~clk;
    integer fd, r, n = 0, errors = 0, changes = 0;
    reg [SW-1:0] last = 0;
    initial begin
        @(posedge clk); #1 rst = 0; valid = 1;
        fd = $fopen(VECTORS, "r");
        while (!$feof(fd)) begin
            r = $fscanf(fd, "%h %h\n", miss, expected);
            if (r == 2) begin
                @(posedge clk); #1;
                if (selected !== expected) begin
                    errors = errors + 1;
                    if (errors < 10) $display("MISMATCH at %0d: selected %0d, C++ %0d", n, selected, expected);
                end
                if (selected != last) changes = changes + 1;
                last = selected;
                n = n + 1;
            end
        end
        $display("selector N=%0d: %0d accesses, %0d selection changes, %0d mismatches", N, n, changes, errors);
        $finish;
    end
endmodule
