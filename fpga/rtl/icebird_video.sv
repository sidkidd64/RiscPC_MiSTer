// SPDX-License-Identifier: GPL-3.0-or-later
// 25.2 MHz, one pixel per clock. The MiSTer framework expects positive sync.
module icebird_video (
    input  wire clk, reset,
    input  wire [1:0] pattern,
    input  wire freeze,
    input  wire use_live, indexed,
    input  wire [23:0] pixel,
    output wire [17:0] pixel_addr,
    output wire vblank,
    output reg [23:0] rgb,
    output reg hs, vs, de
);
    reg [9:0] x = 0, y = 0;
    reg [17:0] desktop_row = 0;
    reg [3:0] row_phase = 0;
    reg [5:0] cell_x = 0, cell_y = 0;
    reg [3:0] band = 0;
    reg [1:0] mode = 0;
    reg show_live = 0;
    reg [9:0] marker = 64;
    reg reverse_dir = 0, restart = 0;

    // Keep sync running during reset and apply controls in vertical blank.
    always @(posedge clk) begin
        if (reset) restart <= 1;
        if (x == 799) begin
            x <= 0;
            cell_x <= 0;
            band <= 0;
            if (y == 524) begin
                y <= 0;
                desktop_row <= 0;
                row_phase <= 0;
                cell_y <= 0;
                mode <= pattern;
                show_live <= use_live;
                restart <= 0;
                if (restart || reset) begin
                    marker <= 64;
                    reverse_dir <= 0;
                end else if (!freeze) begin
                    marker <= reverse_dir ? marker - 10'd2 : marker + 10'd2;
                    if (marker == 566 && !reverse_dir) reverse_dir <= 1;
                    if (marker == 66 && reverse_dir) reverse_dir <= 0;
                end
            end else begin
                y <= y + 1'd1;
                // 256/480 = 8/15. Advance the source row whenever adding
                // eight to the phase reaches fifteen. Keep all 640 columns.
                if (y < 479) begin
                    if (row_phase >= 7) begin
                        row_phase <= row_phase - 4'd7;
                        desktop_row <= desktop_row + 18'd640;
                    end else row_phase <= row_phase + 4'd8;
                end
                cell_y <= (cell_y == 39) ? 6'd0 : cell_y + 1'd1;
            end
        end else begin
            x <= x + 1'd1;
            if (cell_x == 39) begin
                cell_x <= 0;
                band <= band + 1'd1;
            end else cell_x <= cell_x + 1'd1;
        end
    end

    // 320 x 240 indexed test card expanded 2x in each direction.
    // 320 = 256 + 64. Clamp addresses during blanking.
    wire active = x < 640 && y < 480;
    wire [16:0] addr = active ? {y[9:1],8'b0} + {y[9:1],6'b0} + x[9:1] : 17'd0;
    assign pixel_addr = indexed && active ? desktop_row + {8'd0,x} : {1'b0,addr};
    assign vblank = x == 0 && y == 480;
    (* ramstyle = "M10K" *) reg [3:0] card [0:76799];
    initial $readmemh("card.mem", card);
    reg [3:0] index;
    always @(posedge clk) index <= card[addr];

    function automatic [23:0] colour(input [3:0] code);
        case (code)
             `include "palette.vh"
             default: colour = 24'h000000;
        endcase
    endfunction

    function automatic [23:0] bars(input [2:0] n);
        case (n)
            0: bars = 24'hffffff;
            1: bars = 24'hffff00;
            2: bars = 24'h00ffff;
            3: bars = 24'h00ff00;
            4: bars = 24'hff00ff;
            5: bars = 24'hff0000;
            6: bars = 24'h0000ff;
            7: bars = 24'h000000;
        endcase
    endfunction

    // Match the synchronous ROM latency for every pattern and sync signal.
    reg active_q, hs_q, vs_q, card_q, marker_q, live_q;
    reg [23:0] test_q;
    always @(posedge clk) begin
        active_q <= active;
        hs_q <= x >= 656 && x < 752;
        vs_q <= y >= 490 && y < 492;
        card_q <= mode == 0;
        live_q <= show_live;
        marker_q <= x >= marker && x < marker + 10'd8 && y >= 410 && y < 416;
        case (mode)
            1: test_q <= bars(band[3:1]);
            2: begin
                if (x == 0 || y == 0 || x == 639 || y == 479)
                    test_q <= 24'hffffff;
                else if (x == 320 || y == 240) test_q <= 24'h43e8ff;
                else if (!cell_x || !cell_y) test_q <= 24'h707883;
                else test_q <= 24'h000000;
            end
            default: test_q <= {6{band}};
        endcase

        hs <= hs_q;
        vs <= vs_q;
        de <= active_q;
        if (!active_q) rgb <= 24'h000000;
        else if (live_q) rgb <= pixel;
        else if (!card_q) rgb <= test_q;
        else rgb <= marker_q ? 24'hff9c46 : colour(index);
    end
endmodule
