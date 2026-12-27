REM ICEBIRD / ICE ARCADE 85 / SIDKidd & AIce
REM BBC BASIC V. No writes, no external files. All coordinates in screen pixels.
ON ERROR VDU 23,1,1;0;0;0;:IF ERR=17 THEN END ELSE REPORT:PRINT " in Zeile ";ERL:k%=GET:END
DIM glyph$(25),maps$(7,8),routes$(7),pulse$(7)
DIM track%(2),fall%(2),kind%(2),lights%(24),hints%(24),paint%(24),grid%(12,8)
MODE 27
VDU 23,1,0;0;0;0;
PROCcolours
PROCassets
record%=0
REPEAT
PROCmenu
key%=FNkey(-1)
IF key%=49 THEN PROCsky
IF key%=50 THEN PROCpulse
IF key%=51 THEN PROCdrift
IF key%=52 THEN PROCbench
UNTIL key%=81 OR key%=27
VDU 23,1,1;0;0;0;
END

DEF FNkey(wait%)
LOCAL ch%
IF wait%<0 THEN ch%=GET ELSE ch%=INKEY(wait%)
IF ch%=27 THEN VDU 23,1,1;0;0;0;:END
IF ch%>=97 AND ch%<=122 THEN ch%=ch%-32
=ch%

DEF PROCcolours
VDU 19,0,16,6,13,28
VDU 19,1,16,13,28,49
VDU 19,2,16,23,48,74
VDU 19,3,16,41,75,108
VDU 19,4,16,85,134,173
VDU 19,5,16,151,192,218
VDU 19,6,16,191,218,237
VDU 19,7,16,241,249,255
VDU 19,8,16,6,83,98
VDU 19,9,16,16,157,170
VDU 19,10,16,57,233,212
VDU 19,11,16,165,255,235
VDU 19,12,16,237,85,100
VDU 19,13,16,253,141,83
VDU 19,14,16,255,208,99
VDU 19,15,16,253,238,167
ENDPROC

DEF PROCbox(x%,y%,w%,h%,c%)
GCOL 0,c%
MOVE 2*x%,958-2*y%
PLOT 101,2*(x%+w%-1),958-2*(y%+h%-1)
ENDPROC

DEF PROCtri(a%,b%,c%,d%,e%,f%,ink%)
GCOL 0,ink%
MOVE a%*2,958-b%*2
MOVE c%*2,958-d%*2
PLOT 85,e%*2,958-f%*2
ENDPROC

DEF PROCtxt(x%,y%,s$,fg%,bg%)
COLOUR 128+bg%
COLOUR fg%
PRINT TAB(x%,y%);s$;
ENDPROC

DEF PROCbig(t$,x%,y%,s%,fg%)
LOCAL i%,j%,k%,a%,v%,m%,g$
FOR i%=1 TO LEN(t$)
a%=ASC(MID$(t$,i%,1))-65
IF a%>=0 THEN g$=glyph$(a%) ELSE g$="AAAAAAA"
FOR j%=0 TO 6
v%=ASC(MID$(g$,j%+1,1))-65
m%=16
FOR k%=0 TO 4
IF (v% AND m%)<>0 THEN PROCbox(x%+k%*s%,y%+j%*s%,s%,s%,fg%)
m%=m% DIV 2
NEXT k%
NEXT j%
x%=x%+6*s%
NEXT i%
ENDPROC

DEF PROChead(t$,col%)
COLOUR 128
CLS
PROCbox(16,16,608,3,col%)
PROCbox(16,21,608,1,3)
PROCbig(t$,24,34,4,col%)
PROCtxt(51,5,"ICEBIRD   /   ARCADE   85",6,0)
PROCtxt(51,7,"Q  Menue    Esc  Desktop",5,0)
PROCbox(16,77,608,1,3)
PROCbox(16,446,608,1,3)
ENDPROC

DEF PROCmenu
LOCAL i%,x%,y%
COLOUR 128
CLS
FOR i%=0 TO 99
x%=(i%*251+19) MOD 632
y%=(i%*i%*11+23) MOD 189
PROCbox(x%,y%,2,2,2+i% MOD 3)
NEXT i%
PROCtri(0,164,92,76,185,164,2)
PROCtri(92,76,92,164,185,164,3)
PROCtri(0,164,24,110,94,164,8)
PROCtri(440,164,551,70,639,164,2)
PROCtri(551,70,551,164,639,164,3)
PROCtri(523,164,613,106,639,164,8)
PROCbox(0,164,640,2,9)
FOR i%=0 TO 8
PROCbox(14*i%,171+3*i%,640-28*i%,1,2)
NEXT i%
PROCtxt(28,4,"R I S C P C   /   M I S T E R",5,0)
PROCbig("ICE",250,55,8,10)
PROCbig("ARCADE",215,116,6,7)
PROCitem(1,212,"SKYRUN","Flug durch den Eissturm",10)
PROCitem(2,264,"PULS","Ein Netz aus Schaltern",14)
PROCitem(3,316,"DRIFT","Acht Eisfelder im All",13)
PROCitem(4,368,"LABOR","CPU und Grafik messen",6)
PROCtxt(10,54,"1 bis 4  Start       Q oder Esc  Zurueck zum Desktop",7,0)
PROCtxt(10,57,"SIDKidd & AIce                            ICEBIRD 85",5,0)
ENDPROC

DEF PROCitem(n%,y%,name$,desc$,c%)
LOCAL sy%
sy%=(y%+16) DIV 8
PROCbox(80,y%,480,40,1)
PROCbox(80,y%,4,40,c%)
PROCtxt(12,sy%,STR$(n%),c%,1)
PROCbig(name$,127,y%+9,3,c%)
PROCtxt(33,sy%,desc$,6,1)
ENDPROC

DEF PROCfinish(t$,s$,ink%)
LOCAL q%
PROCbox(100,185,440,108,0)
PROCbox(100,185,440,3,ink%)
PROCbox(100,290,440,3,ink%)
PROCbig(t$,320-9*LEN(t$),205,3,ink%)
PROCtxt(40-LEN(s$) DIV 2,30,s$,7,0)
PROCtxt(27,34,"Beliebige Taste zum Menue",5,0)
q%=FNkey(-1)
ENDPROC

REM SKYRUN. Five lanes, a finite run and increasing speed.
DEF PROCsky
LOCAL i%,ch%,old%,timer%,lives%,score%,lane%,passed%,speed%,wait%,done%,prev%
PROChead("SKYRUN",10)
FOR i%=0 TO 5
PROCbox(100+88*i%,98,2,306,3)
NEXT i%
FOR i%=0 TO 4
PROCtxt(18+11*i%,52,STR$(i%+1),5,0)
NEXT i%
PROCtxt(4,57,"A/D  Spur    1-5  Direkt    P  Pause    + Raute    - Mine",6,0)
PROCtxt(2,14,"ZIEL",5,0)
PROCtxt(2,16,"45",7,0)
PROCtxt(2,22,"LEBEN",5,0)
PROCtxt(2,30,"TEMPO",5,0)
PROCtxt(69,14,"PUNKTE",5,0)
PROCtxt(69,22,"KURS",5,0)
PROCtxt(69,30,"BESTE",5,0)
PROCgem(45,334)
PROCmine(577,334)
lives%=3:lane%=2:score%=0:passed%=0:done%=0:speed%=5
PROChud
FOR i%=0 TO 2
track%(i%)=2*i%:fall%(i%)=284-95*i%:kind%(i%)=i% MOD 2
NEXT i%
PROCship(lane%)
PROCtxt(20,54,"Flug starten mit LEERTASTE",10,0)
REPEAT
ch%=FNkey(-1)
UNTIL ch%=32 OR ch%=81
IF ch%=81 THEN ENDPROC
PROCtxt(20,54,"                          ",10,0)
REPEAT
timer%=TIME
old%=lane%
ch%=FNkey(0)
IF ch%=65 AND lane%>0 THEN lane%=lane%-1
IF ch%=68 AND lane%<4 THEN lane%=lane%+1
IF ch%>=49 AND ch%<=53 THEN lane%=ch%-49
IF ch%=80 THEN PROCtxt(23,54,"PAUSE   /   Taste zum Fortsetzen",14,0):ch%=FNkey(-1):PROCtxt(23,54,"                                ",14,0)
IF ch%=81 THEN ENDPROC
IF old%<>lane% THEN PROCbox(120+88*old%,368,49,36,0):PROCship(lane%)
prev%=passed%
FOR i%=0 TO 2
PROCbox(128+88*track%(i%),fall%(i%),33,25,0)
fall%(i%)=fall%(i%)+speed%
IF fall%(i%)>=344 THEN PROChit(i%)
IF kind%(i%)=1 THEN PROCgem(144+88*track%(i%),fall%(i%)+12) ELSE PROCmine(144+88*track%(i%),fall%(i%)+12)
NEXT i%
IF prev%<>passed% THEN PROChud
IF lives%<=0 OR passed%>=45 THEN done%=1
REPEAT
wait%=TIME-timer%
UNTIL wait%>=5 OR wait%<0
UNTIL done%=1
IF lives%=0 THEN PROCfinish("STURM","Punkte  "+STR$(score%),13) ELSE PROCfinish("ZIEL","Punkte  "+STR$(score%),10)
ENDPROC

DEF PROChud
speed%=5+passed% DIV 9
IF score%>record% THEN record%=score%
PROCtxt(2,24,STR$(lives%),13,0)
PROCtxt(2,32,STR$(speed%),7,0)
PROCtxt(69,16,STR$(score%),10,0)
PROCtxt(69,24,STR$(passed%),14,0)
PROCtxt(69,32,STR$(record%),10,0)
ENDPROC

DEF PROChit(idx%)
passed%=passed%+1
IF kind%(idx%)=1 AND track%(idx%)=lane% THEN score%=score%+5
IF kind%(idx%)=0 AND track%(idx%)=lane% THEN lives%=lives%-1
IF kind%(idx%)=0 AND track%(idx%)<>lane% THEN score%=score%+1
fall%(idx%)=102
track%(idx%)=RND(5)-1
kind%(idx%)=RND(2)-1
ENDPROC

DEF PROCship(n%)
LOCAL x%
x%=144+n%*88
PROCtri(x%-20,397,x%,369,x%+20,397,9)
PROCtri(x%,369,x%+20,397,x%,389,11)
PROCbox(x%-2,379,5,9,7)
PROCbox(x%-5,394,11,4,14)
PROCbox(x%-2,398,5,5,13)
ENDPROC

DEF PROCgem(x%,y%)
PROCtri(x%-12,y%,x%,y%-12,x%+12,y%,11)
PROCtri(x%-12,y%,x%,y%+12,x%+12,y%,9)
PROCbox(x%-3,y%-3,7,7,7)
ENDPROC

DEF PROCmine(x%,y%)
PROCbox(x%-13,y%-3,27,7,13)
PROCbox(x%-3,y%-12,7,25,13)
PROCbox(x%-9,y%-8,19,17,12)
PROCbox(x%-5,y%-4,11,9,0)
PROCbox(x%-2,y%-1,5,3,14)
ENDPROC

REM PULS. Each switch reverses itself and its orthogonal neighbours.
DEF PROCpulse
LOCAL lv%,p%,i%,ch%,lit%,moves%,state%
lv%=0
REPEAT
PROChead("PULS",14)
PROCtxt(49,14,"AUFGABE  "+STR$(lv%+1)+" / 8",14,0)
PROCtxt(49,18,"Schalte alle 25 Felder",7,0)
PROCtxt(49,20,"auf tuerkis. Ein Druck",7,0)
PROCtxt(49,22,"wechselt auch die vier",7,0)
PROCtxt(49,24,"angrenzenden Felder.",7,0)
PROCtxt(49,29,"W A S D     Bewegen",6,0)
PROCtxt(49,32,"LEERTASTE   Schalten",6,0)
PROCtxt(49,35,"H           Tipp",6,0)
PROCtxt(49,38,"R           Neustart",6,0)
PROCtxt(49,44,"ZUEGE",5,0)
PROCtxt(49,48,"AKTIV",5,0)
PROCtxt(4,57,"H setzt die Markierung auf einen passenden Schalter.",5,0)
FOR i%=0 TO 24
lights%(i%)=1:hints%(i%)=0:paint%(i%)=-1
NEXT i%
FOR i%=1 TO LEN(pulse$(lv%))
PROCpress(ASC(MID$(pulse$(lv%),i%,1))-65)
NEXT i%
moves%=0:p%=12
REPEAT
lit%=0
FOR i%=0 TO 24
state%=lights%(i%)
lit%=lit%+state%
IF i%=p% THEN state%=state%+2
IF paint%(i%)<>state% THEN PROCcell(i%,p%):paint%(i%)=state%
NEXT i%
PROCtxt(58,44,STR$(moves%)+"     ",14,0)
PROCtxt(58,48,STR$(lit%)+"/25  ",10,0)
ch%=0
IF lit%<>25 THEN ch%=FNkey(-1)
IF ch%=81 THEN ENDPROC
IF ch%=87 AND p%>=5 THEN p%=p%-5
IF ch%=83 AND p%<20 THEN p%=p%+5
IF ch%=65 AND (p% MOD 5)>0 THEN p%=p%-1
IF ch%=68 AND (p% MOD 5)<4 THEN p%=p%+1
IF ch%=32 THEN PROCpress(p%):moves%=moves%+1
IF ch%=72 THEN PROChint
UNTIL lit%=25 OR ch%=82
IF lit%=25 THEN lv%=lv%+1
UNTIL lv%=8
PROCfinish("PULS","Alle acht Netze versorgt",14)
ENDPROC

DEF PROChint
LOCAL i%
FOR i%=24 TO 0 STEP -1
IF hints%(i%)=1 THEN p%=i%
NEXT i%
ENDPROC

DEF PROCpress(n%)
hints%(n%)=1-hints%(n%)
lights%(n%)=1-lights%(n%)
IF n%>=5 THEN lights%(n%-5)=1-lights%(n%-5)
IF n%<20 THEN lights%(n%+5)=1-lights%(n%+5)
IF (n% MOD 5)>0 THEN lights%(n%-1)=1-lights%(n%-1)
IF (n% MOD 5)<4 THEN lights%(n%+1)=1-lights%(n%+1)
ENDPROC

DEF PROCcell(idx%,sel%)
LOCAL x%,y%,tone%,fill%,rim%
x%=32+66*(idx% MOD 5):y%=96+66*(idx% DIV 5)
tone%=4:fill%=1:rim%=2
IF lights%(idx%)=1 THEN tone%=10:fill%=8:rim%=9
IF sel%=idx% THEN rim%=14
PROCbox(x%,y%,62,62,rim%)
PROCbox(x%+3,y%+3,56,56,fill%)
PROCbox(x%+6,y%+6,50,2,tone%)
PROCbox(x%+19,y%+28,24,6,tone%)
IF lights%(idx%)=1 THEN PROCbox(x%+28,y%+19,6,24,tone%)
ENDPROC

REM DRIFT. Slide until a wall stops you. Three diamonds release the dock.
DEF PROCdrift
LOCAL lv%,x%,y%,px%,py%,gx%,gy%,g%,ch%,steps%,dx%,dy%,ready%,hint%,a$
lv%=0
REPEAT
PROChead("DRIFT",13)
PROCtxt(57,14,"SEKTOR  "+STR$(lv%+1)+" / 8",13,0)
PROCtxt(57,18,"Drei Rauten holen",7,0)
PROCtxt(57,20,"und dann ins Tor.",7,0)
PROCtxt(57,24,"W A S D   Gleiten",6,0)
PROCtxt(57,27,"H         Loesung",6,0)
PROCtxt(57,30,"R         Reset",6,0)
PROCtxt(57,35,"RAUTEN",5,0)
PROCtxt(57,38,"ZUEGE",5,0)
PROCtxt(57,41,"MINIMUM",5,0)
PROCtxt(66,41,STR$(LEN(routes$(lv%))),14,0)
PROCtxt(4,57,"Du gleitest immer bis zur naechsten Wand. Q zum Menue.",6,0)
FOR y%=0 TO 8
FOR x%=0 TO 12
a$=MID$(maps$(lv%,y%),x%+1,1)
grid%(x%,y%)=0
IF a$="#" THEN grid%(x%,y%)=1
IF a$="*" THEN grid%(x%,y%)=2
IF a$="X" THEN grid%(x%,y%)=3:gx%=x%:gy%=y%
IF a$="@" THEN px%=x%:py%=y%
NEXT x%
NEXT y%
steps%=0:g%=0:ready%=0:hint%=0
FOR y%=0 TO 8
FOR x%=0 TO 12
PROCtile(x%,y%,grid%(x%,y%),g%)
NEXT x%
NEXT y%
PROCskater(44+32*px%,132+32*py%)
REPEAT
PROCtxt(66,35,STR$(g%)+"/3",10,0)
PROCtxt(66,38,STR$(steps%)+"  ",13,0)
IF hint%=1 THEN PROCtxt(57,47,"AB START",5,0):PROCtxt(57,49,routes$(lv%),14,0)
ch%=FNkey(-1)
IF ch%=81 THEN ENDPROC
IF ch%=72 THEN hint%=1-hint%
IF ch%=72 AND hint%=0 THEN PROCtxt(57,47,"        ",5,0):PROCtxt(57,49,"                   ",14,0)
dx%=0:dy%=0
IF ch%=87 THEN dy%=-1
IF ch%=83 THEN dy%=1
IF ch%=65 THEN dx%=-1
IF ch%=68 THEN dx%=1
IF dx%<>0 OR dy%<>0 THEN PROCslide
UNTIL ready%=1 OR ch%=82
IF ready%=1 THEN lv%=lv%+1
UNTIL lv%=8
PROCfinish("DRIFT","Alle acht Sektoren erreicht",13)
ENDPROC

DEF PROCslide
LOCAL nx%,ny%,sx%,sy%,t%
nx%=px%+dx%:ny%=py%+dy%
IF grid%(nx%,ny%)=1 THEN ENDPROC
steps%=steps%+1
REPEAT
t%=TIME
PROCtile(px%,py%,grid%(px%,py%),g%)
px%=nx%:py%=ny%
IF grid%(px%,py%)=2 AND g%=2 THEN PROCtile(gx%,gy%,3,3)
IF grid%(px%,py%)=2 THEN g%=g%+1:grid%(px%,py%)=0
IF grid%(px%,py%)=3 AND g%=3 THEN ready%=1
PROCtile(px%,py%,grid%(px%,py%),g%)
PROCskater(44+32*px%,132+32*py%)
nx%=px%+dx%:ny%=py%+dy%
REPEAT
UNTIL TIME-t%>=3 OR TIME-t%<0
UNTIL ready%=1 OR grid%(nx%,ny%)=1
ENDPROC

DEF PROCtile(i%,j%,id%,f%)
LOCAL x%,y%,c%
x%=28+i%*32:y%=116+j%*32
IF id%=1 THEN PROCbox(x%,y%,31,31,3):PROCbox(x%+2,y%+2,27,3,5):PROCbox(x%+2,y%+5,3,22,4):ENDPROC
PROCbox(x%,y%,31,31,1)
PROCbox(x%+15,y%+15,2,2,3)
IF id%=2 THEN PROCgem(x%+16,y%+16)
IF id%<>3 THEN ENDPROC
c%=12
IF f%=3 THEN c%=10
PROCbox(x%+3,y%+3,26,26,c%)
PROCbox(x%+7,y%+7,18,18,0)
PROCbox(x%+12,y%+12,8,8,c%)
ENDPROC

DEF PROCskater(x%,y%)
PROCbox(x%-11,y%-11,22,22,13)
PROCbox(x%-9,y%-8,18,9,15)
PROCbox(x%-7,y%-5,14,6,0)
PROCbox(x%+1,y%-4,4,4,10)
PROCbox(x%-6,y%+6,12,2,12)
ENDPROC

REM LABOR. Same sequence and drawing load on every run.
DEF PROCbench
LOCAL seed%,test%,t%,u%,i%,v%,c%,px%,py%,q%
PROChead("LABOR",6)
PROCtxt(4,13,"01   CPU        60000 ganzzahlige Rechenschritte",10,0)
PROCtxt(4,18,"02   GRAFIK      2400 gefuellte Rechtecke",14,0)
PROCtxt(4,50,"Zeiten in Hundertstelsekunden. Kleinere Werte sind schneller.",6,0)
PROCtxt(4,53,"Gleiche ROM, Maschine und Diagnoseeinstellung verwenden.",5,0)
PROCtxt(4,57,"Messung laeuft. Bitte kurz warten.",7,0)
seed%=1:test%=0
t%=TIME
FOR i%=1 TO 60000
seed%=(seed%*109+89) AND 65535
test%=test% EOR seed%
NEXT i%
u%=TIME-t%
PROCtxt(57,13,STR$(u%)+" cs",7,0)
seed%=7
t%=TIME
FOR i%=1 TO 2400
seed%=(seed%*109+89) AND 65535
px%=32+(seed% MOD 564)
py%=184+((seed% DIV 64) MOD 178)
c%=2+(seed% MOD 14)
GCOL 0,c%
MOVE 2*px%,958-2*py%
PLOT 101,2*px%+22,936-2*py%
NEXT i%
v%=TIME-t%
PROCtxt(57,18,STR$(v%)+" cs",7,0)
PROCtxt(4,21,"CPU-Pruefsumme  "+STR$(test%)+"   Soll 2112",7,0)
IF test%=2112 THEN PROCtxt(57,21,"OK",10,0) ELSE PROCtxt(57,21,"FEHLER",12,0)
PROCtxt(4,57,"Beliebige Taste zum Menue.         ",7,0)
q%=FNkey(-1)
ENDPROC
