// SPDX-License-Identifier: GPL-3.0-or-later
// 40 MHz, 25.2 MHz VGA via clock enable. The MiSTer framework expects positive sync.
module icebird_video (
    input  wire clk,
    input  wire [1:0] pattern,
    input  wire use_live, indexed, vga, svga,
    input  wire [23:0] pixel,
    output wire [18:0] pixel_addr,
    output wire [9:0] pixel_x,
    output wire [8:0] pixel_y,
    output wire vblank,
    output reg ce, timing_svga,
    output reg [23:0] rgb,
    output reg hs, vs, de
);
    reg [10:0] x = 0;
    reg [9:0] y = 0;
    reg wide = 0;
    // The only clock is clk. VGA advances 63 of every 100 cycles.
    // Time the next full raster from the committed bank during blanking.
    // Keep the 640x480 test card and its patterns when Source = Test Only.
    reg [6:0] phase = 0;
    wire step = wide || phase >= 7'd37;
    always @(posedge clk)
        if (wide) phase <= 0;
        else phase <= step ? phase - 7'd37 : phase + 7'd63;
    reg [17:0] desktop_row = 0;
    reg [3:0] row_phase = 0;
    reg [5:0] cell_x = 0, cell_y = 0;
    reg [3:0] band = 0;
    reg [1:0] mode = 0;
    reg show_live = 0;

    // Latch the source and pattern only at the frame boundary.
    always @(posedge clk) if (step) begin
        if (x == (wide ? 11'd1055 : 11'd799)) begin
            x <= 0;
            cell_x <= 0;
            band <= 0;
            if (y == (wide ? 10'd627 : 10'd524)) begin
                wide <= use_live && svga;
                y <= 0;
                desktop_row <= 0;
                row_phase <= 0;
                cell_y <= 0;
                mode <= pattern;
                show_live <= use_live;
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
    wire active = wide ? x < 800 && y < 600 : x < 640 && y < 480;
    wire [16:0] addr = active ? {y[9:1],8'b0} + {y[9:1],6'b0} + x[9:1] : 17'd0;
    // Keep the native VGA fetch position running under both the OSD and
    // Test Only. Both native modes use linear byte addresses.
    reg [18:0] vga_pos = 0;
    always @(posedge clk) begin
        if (vblank) vga_pos <= 0;
        else if (step && active) vga_pos <= vga_pos + 1'd1;
    end
    assign pixel_addr = !active ? 19'd0 : vga ? vga_pos :
                        indexed ? {1'b0,desktop_row} + {8'd0,x} : {2'b0,addr};
    // Cursor coordinates for VIDC20. A pair of VGA pixels shares one pen.
    assign pixel_x = x[10:1];
    assign pixel_y = y[8:0];
    assign vblank = step && x == 0 && y == (wide ? 10'd600 : 10'd480);
    // Each 16 x 8 block of HDMI pixels selects an 8 x 4 tile in the
    // 320 x 240 artwork. Combinational decode keeps the same latency
    // as the linear card ROM. Blanking addresses are harmless.
    function automatic [9:0] tile_at(input [11:0] tile_number);
        case (tile_number)
             `include "tiles.vh"
             default: tile_at = 10'd0;
        endcase
    endfunction
    wire [9:0] tile_id = tile_at({y[8:3], x[9:4]});
    wire [14:0] tile_addr = {tile_id, y[2:1], x[3:1]};
    (* ramstyle = "M10K" *) reg [7:0] card [0:32767];
    initial $readmemh("card.mem", card);
    reg [7:0] tile_index;
    always @(posedge clk) tile_index <= card[tile_addr];
    wire [6:0] index = tile_index[6:0];

    function automatic [23:0] colour(input [6:0] code);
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
    reg active_q, hs_q, vs_q, card_q, live_q;
    reg step_q = 0, wide_q = 0;
    reg [23:0] test_q;
    always @(posedge clk) begin
        step_q <= step;
        wide_q <= wide;
        active_q <= active;
        hs_q <= wide ? x >= 840 && x < 968 : x >= 656 && x < 752;
        vs_q <= wide ? y >= 601 && y < 605 : y >= 490 && y < 492;
        card_q <= mode == 0;
        live_q <= show_live;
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

        // CE accompanies the registered outputs, not the address
        // generator. Hold all pins on the unused VGA cycles.
        ce <= step_q;
        if (step_q) begin
            timing_svga <= wide_q;
            hs <= hs_q;
            vs <= vs_q;
            de <= active_q;
            if (!active_q) rgb <= 24'h000000;
            else if (live_q) rgb <= pixel;
            else if (!card_q) rgb <= test_q;
            else rgb <= colour(index);
        end
    end
endmodule
