// SPDX-License-Identifier: GPL-3.0-or-later
// 25.2 MHz, one pixel per clock. The MiSTer framework expects positive sync.
module icebird_video (
    input  wire clk, reset,
    input  wire [1:0] pattern,
    input  wire freeze,
    input  wire use_live, indexed, vga, osd_open,
    input  wire [23:0] pixel,
    output wire [18:0] pixel_addr,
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
    reg show_ribbon = 0;
    reg [7:0] scroll = 0;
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
                show_ribbon <= osd_open;
                scroll <= (show_ribbon && osd_open) ? scroll + 8'd1 : 8'd0;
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
    // Keep the native VGA fetch position running under both the OSD and
    // Test Only. The DDR reader sees one linear 640x480 raster per frame.
    reg [18:0] vga_pos = 0;
    always @(posedge clk) begin
        if (vblank) vga_pos <= 0;
        else if (active) vga_pos <= vga_pos + 1'd1;
    end
    assign pixel_addr = !active ? 19'd0 : vga ? vga_pos :
                        indexed ? {1'b0,desktop_row} + {9'd0,x} : {2'b0,addr};
    assign vblank = x == 0 && y == 480;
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

    // ICEBIRD EDITION and a small diamond. Each slot contains eight rows
    // from the top down, MSB first. Two copies fit in the 512-pixel strip.
    function automatic [7:0] title_row(input [3:0] slot, input [2:0] row);
        reg [63:0] glyph;
        begin
            case (slot)
                0,4,10,12: glyph = 64'h7e18181818187e00; // I
                        1: glyph = 64'h3c66606060663c00; // C
                      2,8: glyph = 64'h7e60607c60607e00; // E
                        3: glyph = 64'h7c66667c66667c00; // B
                        5: glyph = 64'h7c66667c786c6600; // R
                      6,9: glyph = 64'h786c6666666c7800; // D
                       11: glyph = 64'h7e18181818181800; // T
                       13: glyph = 64'h3c66666666663c00; // O
                       14: glyph = 64'h66767e7e6e666600; // N
                       15: glyph = 64'h0000183c18000000;
                  default: glyph = 64'd0;
            endcase
            title_row = glyph[{~row,3'b000} +: 8];
        end
    endfunction

    // A synchronized MiSTer OSD flag gates the whole ribbon at frame start.
    // Only the outgoing RGB changes. Guest VRAM and video timing stay intact.
    wire [7:0] column = x[7:0] + scroll - {6'd16,~y[3:2]};
    wire [7:0] row_bits = title_row(column[7:4],y[3:1]);
    wire ink = row_bits[7-column[3:1]];
    wire [4:0] slash = x[4:0] + {2'b00,y[3:1]};
    reg [23:0] ribbon_colour;
    always @* begin
        ribbon_colour = y[0] ? 24'h081226 : 24'h0e2040;
        if (y == 440 || y == 471) ribbon_colour = 24'h2284c6;
        else if (y[9:4] == 6'd28) begin // y = 448..463
            if (x < 64 || x >= 576) begin
                if (slash[2] && slash >= 8 && y[3:1] != 7)
                    ribbon_colour = x < 64 ? 24'h43e8ff : 24'hff9c46;
            end else if (ink) begin
                case ({column[7],y[3:2]})
                    0: ribbon_colour = 24'hffffff;
                    1: ribbon_colour = 24'h96f3ff;
                    2: ribbon_colour = 24'h43e8ff;
                    3: ribbon_colour = 24'h2284c6;
                    4: ribbon_colour = 24'hfff1c8;
                    5: ribbon_colour = 24'hffda83;
                    6: ribbon_colour = 24'hff9c46;
                    7: ribbon_colour = 24'hff643a;
                endcase
            end
        end
    end

    // Match the synchronous ROM latency for every pattern and sync signal.
    reg active_q, hs_q, vs_q, card_q, marker_q, live_q, ribbon_q;
    reg [23:0] test_q, ribbon_rgb;
    always @(posedge clk) begin
        active_q <= active;
        hs_q <= x >= 656 && x < 752;
        vs_q <= y >= 490 && y < 492;
        card_q <= mode == 0;
        live_q <= show_live;
        ribbon_q <= show_ribbon && x >= 32 && x < 608 && y >= 440 && y < 472;
        ribbon_rgb <= ribbon_colour;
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
        else if (ribbon_q) rgb <= ribbon_rgb;
        else if (live_q) rgb <= pixel;
        else if (!card_q) rgb <= test_q;
        else rgb <= marker_q ? 24'hff9c46 : colour(index);
    end
endmodule
