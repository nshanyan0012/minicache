// Tree pseudo-LRU for one set: WAYS-1 node bits (heap order, node n at bit n-1).
// A node bit says where the victim is: 0 = left subtree, 1 = right subtree.
// Same algorithm as TreePlruPolicy in src/Policies.cpp. op as in lru_core.
module plru_core #(parameter WAYS = 8, parameter W = 3) (
    input  wire [WAYS-2:0] state_in,
    input  wire [1:0]      op,
    input  wire [W-1:0]    way,
    output reg  [WAYS-2:0] state_out,
    output reg  [W-1:0]    victim
);
    integer level, node;
    reg [W-1:0] target;
    reg dir;
    always @* begin
        node = 1;
        for (level = 0; level < W; level = level + 1)
            node = 2 * node + state_in[node - 1];
        victim = node - WAYS;

        target = (op == 2'd3) ? victim : way;
        state_out = state_in;
        node = 1;
        if (op != 2'd0)
            for (level = 0; level < W; level = level + 1) begin
                dir = target[W - 1 - level];
                state_out[node - 1] = ~dir;   // point away from the used way
                node = 2 * node + dir;
            end
    end
endmodule
