// True LRU for one set. State: an age (rank) per way, 0 = most recently used,
// WAYS-1 = least recently used. W = log2(WAYS) bits per way.
// op: 1 = hit on `way`, 2 = fill an empty `way`, 3 = miss in a full set
//     (evict `victim` and fill it). The state lives in a RAM; this is the logic
//     between reading and writing back one set.
module lru_core #(parameter WAYS = 8, parameter W = 3) (
    input  wire [WAYS*W-1:0] state_in,
    input  wire [1:0]        op,
    input  wire [W-1:0]      way,
    output reg  [WAYS*W-1:0] state_out,
    output reg  [W-1:0]      victim
);
    integer i;
    reg [W-1:0] target, age_t;
    always @* begin
        victim = {W{1'b0}};
        for (i = 0; i < WAYS; i = i + 1)
            if (state_in[i*W +: W] == WAYS - 1) victim = i[W-1:0];

        target = (op == 2'd3) ? victim : way;
        age_t = state_in[target*W +: W];
        state_out = state_in;
        if (op != 2'd0)
            for (i = 0; i < WAYS; i = i + 1)
                if (i[W-1:0] == target)
                    state_out[i*W +: W] = {W{1'b0}};
                else if (state_in[i*W +: W] < age_t)
                    state_out[i*W +: W] = state_in[i*W +: W] + 1'b1;
    end
endmodule
