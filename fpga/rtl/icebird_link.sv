// SPDX-License-Identifier: GPL-3.0-or-later
// One outstanding Avalon request. The HPS publishes a ticket only after
// completing a frame. Acknowledge only after the video bank has switched.
module icebird_link (
    input  wire clk, reset, vblank,
    input  wire [17:0] pixel_addr,
    output wire [23:0] pixel,
    output wire live, indexed,
    output wire [28:0] addr,
    output wire [7:0] burst,
    output wire rd, wr,
    output reg  [63:0] wdata,
    input  wire busy, ready,
    input  wire [63:0] rdata
);
    // Byte addresses. The 64-bit DDR port takes bits 31..3.
    localparam [31:0] STATUS = 32'h34000000, HEADER = 32'h34000040,
                     EVEN_BUF = 32'h34040000, ODD_BUF = 32'h34080000;
    localparam [3:0] IDLE=0, BEACON=1, REQUEST=2, HEADER_DATA=3,
                     READ_BLOCK=4, COPY=5, CHECK=6, CHECK_DATA=7, PENDING=8;
    reg [3:0] state = IDLE;
    reg [23:0] ack;
    reg [31:0] last_header;
    wire [23:0] ticket = last_header[23:0];
    wire [31:0] base = ticket[0] ? ODD_BUF : EVEN_BUF;
    wire loading_indexed = last_header[31:24] == 8'h42;
    reg primed, front, front_indexed, notify_hps;
    reg [7:0] tick;
    reg [4:0] age;
    reg [13:0] delay_count;
    reg [14:0] word_no;
    wire accept_word = state == COPY && ready;
    assign live = age < 30;
    assign indexed = front_indexed;
    assign rd = state == REQUEST || state == READ_BLOCK || state == CHECK;
    assign wr = state == BEACON;
    assign burst = (state == READ_BLOCK || state == COPY) ? 8'd32 : 8'd1;
    assign addr = wr ? STATUS[31:3] :
                  (state == READ_BLOCK || state == COPY) ?
                  (base[31:3] + {14'b0,word_no[14:5],5'b0}) : HEADER[31:3];

    // Two full banks. The scanout port is never held up by DDR latency.
    (* ramstyle = "M10K" *) reg [63:0] frames [0:38399];
    wire [15:0] write_index = {1'b0,word_no} + (front ? 16'd0 : 16'd19200);
    wire [14:0] scan_word = indexed ? {1'b0,pixel_addr[17:4]} : pixel_addr[16:2];
    wire [15:0] read_index = {1'b0,scan_word} + (front ? 16'd19200 : 16'd0);
    reg [63:0] scan;
    reg [3:0] lane;
    // A 640x256 image uses 10,240 words at 16 pixels per word. Its last
    // burst contains 16 packed 0x00RRGGBB entries followed by padding.
    // Keep a palette for each bank so a palette change cannot tear.
    reg [47:0] palette [0:15];
    wire in_palette = loading_indexed && word_no >= 15'd10240;
    always @(posedge clk) begin
        if (accept_word && !in_palette) frames[write_index] <= rdata;
        if (accept_word && in_palette && word_no < 15'd10248)
            palette[{~front,word_no[2:0]}] <= {rdata[55:32],rdata[23:0]};
        scan <= frames[read_index];
        lane <= pixel_addr[3:0];
    end
    wire [15:0] direct = scan[lane[1:0]*16 +: 16];
    wire [3:0] pen = scan[lane*4 +: 4];
    wire [47:0] pair_rgb = palette[{front,pen[3:1]}];
    assign pixel = indexed ? (pen[0] ? pair_rgb[47:24] : pair_rgb[23:0]) :
                   {direct[15:11],direct[15:13],direct[10:5],direct[10:9],
                    direct[4:0],direct[4:2]};

    // reset is only the MiSTer system reset, paired with the framework's
    // DDR terminator. OSD changes never cancel a burst.
    always @(posedge clk) begin
        if (reset) begin
            state <= IDLE;
            tick <= 0;
            ack <= 0;
            front <= 0;
            front_indexed <= 0;
            primed <= 0;
            last_header <= 0;
            age <= 30;
            notify_hps <= 0;
            delay_count <= 0;
            word_no <= 0;
            wdata <= 0;
        end else begin
            if (vblank) begin
                tick <= tick + 1'd1;
                notify_hps <= 1;
                if (age < 30) age <= age + 1'd1;
            end
            if (delay_count != 0) delay_count <= delay_count - 1'd1;

            case (state)
                IDLE: begin
                    if (notify_hps) begin
                        notify_hps <= vblank;
                        wdata <= {32'h49423432,tick,ack};
                        state <= BEACON;
                    end else if (!delay_count) state <= REQUEST;
                end
                BEACON: if (!busy) state <= IDLE;
                REQUEST: if (!busy) state <= HEADER_DATA;
                HEADER_DATA: if (ready) begin
                    // Ignore the initial DDR contents, even if a previous
                    // run left a valid ticket in memory.
                    primed <= 1;
                    last_header <= rdata[31:0];
                    if (primed && rdata[31:0] != last_header && rdata[23:0] != 0 &&
                        (rdata[31:24] == 8'h41 || rdata[31:24] == 8'h42)) begin
                        word_no <= 0;
                        state <= READ_BLOCK;
                    end else begin
                        delay_count <= 14'h3fff;
                        state <= IDLE;
                    end
                end
                READ_BLOCK: if (!busy) state <= COPY;
                COPY: if (ready) begin
                    if (word_no == (loading_indexed ? 15'd10271 : 15'd19199))
                        state <= CHECK;
                    else begin
                        word_no <= word_no + 1'd1;
                        if (&word_no[4:0]) state <= READ_BLOCK;
                    end
                end
                CHECK: if (!busy) state <= CHECK_DATA;
                CHECK_DATA: if (ready)
                    state <= (rdata[31:0] == last_header) ? PENDING : IDLE;
                PENDING: if (vblank) begin
                    front <= ~front;
                    front_indexed <= loading_indexed;
                    age <= 0;
                    ack <= ticket;
                    state <= IDLE;
                end
                default: state <= IDLE;
            endcase
        end
    end
endmodule
