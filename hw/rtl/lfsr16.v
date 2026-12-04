// 16-bit Galois LFSR (x^16 + x^14 + x^13 + x^11 + 1), one for the whole cache.
// Random replacement: on a miss in a full set the LFSR advances and its low
// bits are the victim. Same as RandomPolicy in src/Policies.cpp.
module lfsr16 #(parameter W = 3, parameter [15:0] SEED = 16'hACE1) (
    input  wire         clk,
    input  wire         rst,
    input  wire         advance,
    output wire [W-1:0] victim
);
    reg  [15:0] q;
    wire [15:0] nxt = q[0] ? ((q >> 1) ^ 16'hB400) : (q >> 1);
    assign victim = nxt[W-1:0];
    always @(posedge clk)
        if (rst) q <= SEED;
        else if (advance) q <= nxt;
endmodule
