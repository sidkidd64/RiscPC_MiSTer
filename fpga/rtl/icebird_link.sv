// SPDX-License-Identifier: GPL-3.0-or-later
// One outstanding Avalon request. The HPS publishes a ticket only after
// completing a frame. Acknowledge only after the video bank has switched.
module icebird_link (
    input  wire clk, reset, vblank,
    input  wire [16:0] pixel_addr,
    output wire [15:0] pixel,
    output wire live,
    output wire [28:0] addr,
    output wire [7:0] burst,
    output wire rd, wr,
    output reg  [63:0] wdata,
    input  wire busy, ready,
    input  wire [63:0] rdata
);
    // Word addresses on the 64-bit core port (byte address / 8).
    localparam [28:0] STATUS = 32'h34000000 >> 3, HEADER = 32'h34000040 >> 3,
                     EVEN_BUF = 32'h34040000 >> 3, ODD_BUF = 32'h34080000 >> 3;
    localparam [3:0] IDLE=0, BEACON=1, REQUEST=2, HEADER_DATA=3,
                     READ_BLOCK=4, COPY=5, CHECK=6, CHECK_DATA=7, PENDING=8;
    reg [3:0] state = IDLE;
    reg [23:0] ticket, ack;
    reg [31:0] last_header;
    reg primed, front, notify_hps;
    reg [7:0] tick;
    reg [4:0] age;
    reg [13:0] delay_count;
    reg [14:0] word_no;
    wire accept_word = state == COPY && ready;
    assign live = age < 30;
    assign rd = state == REQUEST || state == READ_BLOCK || state == CHECK;
    assign wr = state == BEACON;
    assign burst = (state == READ_BLOCK || state == COPY) ? 8'd32 : 8'd1;
    assign addr = wr ? STATUS :
                  (state == READ_BLOCK || state == COPY) ?
                  ((ticket[0] ? ODD_BUF : EVEN_BUF) + {14'b0,word_no[14:5],5'b0}) :
                  HEADER;

    // Two full banks. The scanout port is never held up by DDR latency.
    (* ramstyle = "M10K" *) reg [63:0] frames [0:38399];
    wire [15:0] write_index = {1'b0,word_no} + (front ? 16'd0 : 16'd19200);
    wire [15:0] read_index = {1'b0,pixel_addr[16:2]} + (front ? 16'd19200 : 16'd0);
    reg [63:0] scan;
    reg [1:0] lane;
    always @(posedge clk) begin
        if (accept_word) frames[write_index] <= rdata;
        scan <= frames[read_index];
        lane <= pixel_addr[1:0];
    end
    assign pixel = scan[lane*16 +: 16];

    // reset is only the MiSTer system reset, paired with the framework's
    // DDR terminator. OSD changes never cancel a burst.
    always @(posedge clk) begin
        if (reset) begin
            state <= IDLE;
            tick <= 0;
            ack <= 0;
            ticket <= 0;
            front <= 0;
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
                        wdata <= {32'h49423431,tick,ack};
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
                    if (primed && rdata[31:0] != last_header &&
                        rdata[31:24] == 8'h41 && rdata[23:0] != 0) begin
                        ticket <= rdata[23:0];
                        word_no <= 0;
                        state <= READ_BLOCK;
                    end else begin
                        delay_count <= 14'h3fff;
                        state <= IDLE;
                    end
                end
                READ_BLOCK: if (!busy) state <= COPY;
                COPY: if (ready) begin
                    if (word_no == 15'd19199) state <= CHECK;
                    else begin
                        word_no <= word_no + 1'd1;
                        if (&word_no[4:0]) state <= READ_BLOCK;
                    end
                end
                CHECK: if (!busy) state <= CHECK_DATA;
                CHECK_DATA: if (ready)
                    state <= (rdata[31:0] == {8'h41,ticket}) ? PENDING : IDLE;
                PENDING: if (vblank) begin
                    front <= ~front;
                    age <= 0;
                    ack <= ticket;
                    state <= IDLE;
                end
                default: state <= IDLE;
            endcase
        end
    end
endmodule
