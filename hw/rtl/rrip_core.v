// RRIP for one set: a 2-bit RRPV per way (0 = re-used soon .. 3 = distant).
// Victim: first way with RRPV 3; if none, all ways are aged until one is 3.
// That loop is done at once: add (3 - max RRPV) to every way.
// Insertion value comes from outside (SRRIP: 2; BRRIP: 3, or 2 once in 32).
module rrip_core #(parameter WAYS = 8, parameter W = 3) (
    input  wire [2*WAYS-1:0] state_in,
    input  wire [1:0]        op,
    input  wire [W-1:0]      way,
    input  wire [1:0]        insert,
    output reg  [2*WAYS-1:0] state_out,
    output reg  [W-1:0]      victim
);
    integer i;
    reg [1:0] mx;
    reg [2*WAYS-1:0] aged;
    reg found;
    always @* begin
        mx = 2'd0;
        for (i = 0; i < WAYS; i = i + 1)
            if (state_in[2*i +: 2] > mx) mx = state_in[2*i +: 2];
        for (i = 0; i < WAYS; i = i + 1)
            aged[2*i +: 2] = state_in[2*i +: 2] + (2'd3 - mx);
        victim = {W{1'b0}};
        found = 1'b0;
        for (i = 0; i < WAYS; i = i + 1)
            if (!found && state_in[2*i +: 2] == mx) begin
                victim = i[W-1:0];
                found = 1'b1;
            end

        state_out = state_in;
        case (op)
            2'd1: state_out[2*way +: 2] = 2'd0;
            2'd2: state_out[2*way +: 2] = insert;
            2'd3: begin
                state_out = aged;
                state_out[2*victim +: 2] = insert;
            end
            default: ;
        endcase
    end
endmodule
