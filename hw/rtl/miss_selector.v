// The online learner of the selectors (MissSelector in include/Policies.h).
// N saturating 10-bit miss counters. In one access, candidate i may miss
// (miss[i]). Misses are applied in order i = 0..N-1: increment, and if the
// counter reaches 1023, halve all counters (exponential forgetting).
// Then `selected` becomes the candidate with the fewest misses (ties keep it).
// `next_selected` is that new choice already in the current cycle (the C++ model
// updates the choice before the victim of the same access is chosen).
// PIPE = 1 (pipelined learner, C++ MissSelector::missMask + update first):
// all misses are added in parallel and one check halves the counters; `selected`
// is the minimum of the REGISTERED counters, updated every cycle.
module miss_selector #(parameter N = 3, parameter SW = 2, parameter PIPE = 0) (
    input  wire          clk,
    input  wire          rst,
    input  wire          valid,     // an access to a sampled set
    input  wire [N-1:0]  miss,
    output reg  [SW-1:0] selected,
    output wire [SW-1:0] next_selected
);
    reg [10*N-1:0] cnt, c;
    reg [SW-1:0] best;
    reg full;
    assign next_selected = PIPE ? selected : (valid ? best : selected);
    integer i, j;
    always @* begin
        c = cnt;
        full = 1'b0;
        if (PIPE) begin
            for (i = 0; i < N; i = i + 1)
                if (miss[i]) begin
                    c[10*i +: 10] = c[10*i +: 10] + 1'b1;
                    if (c[10*i +: 10] == 10'd1023) full = 1'b1;
                end
            if (full)
                for (j = 0; j < N; j = j + 1) c[10*j +: 10] = c[10*j +: 10] >> 1;
            best = selected;  // minimum of the registered counters
            for (i = 0; i < N; i = i + 1)
                if (cnt[10*i +: 10] < cnt[10*best +: 10]) best = i[SW-1:0];
        end else begin
            for (i = 0; i < N; i = i + 1)
                if (miss[i]) begin
                    c[10*i +: 10] = c[10*i +: 10] + 1'b1;
                    if (c[10*i +: 10] == 10'd1023)
                        for (j = 0; j < N; j = j + 1) c[10*j +: 10] = c[10*j +: 10] >> 1;
                end
            best = selected;
            for (i = 0; i < N; i = i + 1)
                if (c[10*i +: 10] < c[10*best +: 10]) best = i[SW-1:0];
        end
    end
    always @(posedge clk)
        if (rst) begin
            cnt <= {10*N{1'b0}};
            selected <= {SW{1'b0}};
        end else begin
            if (valid) cnt <= c;
            if (valid || PIPE) selected <= best;
        end
endmodule
