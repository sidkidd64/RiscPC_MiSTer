// SPDX-License-Identifier: GPL-3.0-or-later
// Unit-level scanout oracle. The end-to-end DDR and PCM path is in test_svga.
`timescale 1ns/1ps
module check_raw;
    reg clk=0, reset=0, vblank=0;
    wire [10:0] ps2_key=0;
    wire [24:0] ps2_mouse=0;
    wire input_blocked=0, stop_desktop=0, start_desktop=0;
    wire [12:0] profile=6'h37;
    wire launch_ready,launching,live,indexed,vga,svga,rd,wr; wire busy=0;
    wire [2:0] launch_error,kbd_leds,kbd_led_use;
    wire [15:0] pcm_left,pcm_right;
    wire [28:0] addr;
    wire [7:0] burst;
    wire [63:0] wdata;
    reg [63:0] rdata;
    reg ready;
    reg [18:0] pixel_addr=0;
    reg [9:0] pixel_x=0;
    reg [8:0] pixel_y=0;
    wire [23:0] pixel;
    icebird_link dut(.*);
    integer i,j,p,x,y,dx,n,d,pixels=0;
    reg [63:0] vals;
    reg [23:0] expected;
    task edge76;
        begin #1 clk=1;#1 clk=0;#1;end
    endtask
    function automatic [31:0] entry(input integer k,b);
        entry=((k*71+b*45)&255) | (((k*97+b*3)&255)<<8) | (((k*139+b*177)&255)<<16);
    endfunction
    function automatic [23:0] rgb(input integer val,b);
        integer a,g,c;
        begin
            a=entry(val%256,b);g=entry((val/16)%256,b);c=entry(val/256,b);
            rgb={a[7:0],g[15:8],c[23:16]};
        end
    endfunction
    task check_sample;
        begin
            #1;
            if(pixel!==expected) $fatal(1,"got %h expected %h bank=%d x=%d y=%d idx=%d lane=%d",pixel,expected,p,x,y,i,j);
            pixels=pixels+1;
        end
    endtask
    initial begin
        reset=1; edge76(); reset=0;
        for(p=0;p<2;p=p+1)begin
            dut.front=p;
            dut.front_vga=1; dut.front_raw=1;
            dut.last_header=32'h56000001; ready=1;
            for(i=0;i<640;i=i+1)begin
                dut.state=5; dut.word_no=i;
                rdata={entry(2*i+1,p),entry(2*i,p)};
                if(i==128) rdata=64'h00a7381f00000140;
                if(i==129) rdata=64'h0011aabb00c6d090;
                if(i>=160) rdata=64'h1be4c6361be4c636 ^ {16{i[3:0]}};
                edge76();
            end
            ready=0; dut.front=!p; dut.fetched=38400;
            for(i=0;i<65536;i=i+1)begin
                for(n=0;n<4;n=n+1) vals[n*16+:16]=(i+15301*n)%65536;
                dut.stream[0]=vals;
                for(j=0;j<8;j=j+1)begin
                    pixel_addr=j; edge76();
                    expected=rgb((i+15301*(j/2))%65536,p);
                    check_sample();
                end
            end
            for(x=-31;x<=320;x=x+1)
              for(y=0;y<480;y=y+1) begin
                dut.cursor_x[!p]=x;
                pixel_x=(x+31+13*y)%320; pixel_y=y;
                dx=pixel_x-x;
                vals=64'h1be4c6361be4c636 ^ {16{y[3:0]}};
                d=(dx>=0 && dx<32)?vals[2*dx+:2]:0;
                edge76();
                case(d)
                  1: expected=24'ha7381f;
                  2: expected=24'hc6d090;
                  3: expected=24'h11aabb;
                  default:expected=rgb((65535+15301*3)%65536,p);
                endcase
                check_sample();
              end
        end
        $display("PASS: %d samples in integrated raw data path, all codes and lanes on both palette banks, every cursor row and X",pixels); $finish;
    end
endmodule
