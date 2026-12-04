// FIFO (round robin) for one set: a W-bit pointer to the next victim.
// A fill of way w moves the pointer to w + 1. Hits change nothing.
module fifo_core #(parameter WAYS = 8, parameter W = 3) (
    input  wire [W-1:0] state_in,
    input  wire [1:0]   op,
    input  wire [W-1:0] way,
    output reg  [W-1:0] state_out,
    output wire [W-1:0] victim
);
    assign victim = state_in;
    always @* begin
        state_out = state_in;
        if (op == 2'd2) state_out = way + 1'b1;
        if (op == 2'd3) state_out = state_in + 1'b1;
    end
endmodule
