#include <stdio.h>
#include <string.h>
#include <math.h>
#include "../core/chill.h"
static int fails, checks;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)
static char o[4096];
static void pr(void *x, const char *s) { (void)x; strcat(o, s); }
static const char *cmd(chill *c, const char *s, u32 t) { o[0]=0; chill_command(c, s, t, pr, 0); return o; }
#define OK(s) (strcmp(s, "OK\r\n") == 0)
#define ERR(s) (strncmp(s, "ERR ", 4) == 0)

static void feed(chill *c, u32 t)       /* idle controller at -10/0/20 C */
{
    static const u8 r[5][8] = {{1,255,255,255,255,255,255},{2,255,255,255,255},{3},
        {4,75,75,75,75,0xC8,0},{5,25,25,0,0,0xA7,0x8C,0x59}};
    int i; for (i = 0; i < 5; i++) chill_record(c, r[i], t);
}
static void echo(chill *c, const u8 *p, u32 t)  /* controller accepts packet p */
{
    u8 r[8]; memcpy(r, p+48, 8); r[0]=4; r[7]=0; chill_record(c, r, t);
    memcpy(r, p+56, 8); r[0]=5; chill_record(c, r, t);
}

int main(int argc, char **argv)
{
    chill c; u8 p[CHILL_OUT]; int i, t; u32 now = 1000; u8 raw[2];

    /* set points: bytes captured from the original software; the ones the board
       starts with read -10, 0 and 20; every whole degree survives a round trip */
    CHECK(chill_c2set(-50)==240 && chill_c2set(-10)==168 && chill_c2set(0)==141);
    CHECK(chill_c2set(20)==90 && chill_c2set(50)==41);
    CHECK(chill_set2c(0xA7)==-10 && chill_set2c(0x8C)==0 && chill_set2c(0x59)==20);
    CHECK(chill_set2c(255)==-50 && chill_set2c(0)==50);
    for (i = -50; i <= 50; i++) CHECK(chill_set2c(chill_c2set(i)) == i);
    /* contrast: 5 % steps are exact, as in the original */
    CHECK(chill_contrast_raw(0)==80 && chill_contrast_raw(60)==32 && chill_contrast_raw(100)==0);
    for (i = 0; i <= 100; i += 5) CHECK(chill_contrast(chill_contrast_raw(i)) == i);
    for (i = 0; i < 256; i++) CHECK(chill_contrast((u8)i) >= 0 && chill_contrast((u8)i) <= 100);

    /* temperature: 10k must read 25 C; open and shorted inputs are absent */
    { double v = 3.3*10/32; int adc = (int)floor((v-0.001)/3.3*1023+0.5);
      raw[0]=(u8)(adc>>2); raw[1]=(u8)((adc&3)<<6);
      CHECK(chill_temp10(raw,&t) && t >= 245 && t <= 255); }
    raw[0]=255; raw[1]=0xFF; CHECK(!chill_temp10(raw,&t));
    raw[0]=255; raw[1]=0x7F; CHECK(!chill_temp10(raw,&t));
    raw[0]=254; raw[1]=0xFE; CHECK(!chill_temp10(raw,&t));  /* 1019, seen on a real board */
    raw[0]=253; raw[1]=0; CHECK(!chill_temp10(raw,&t));
    raw[0]=250; raw[1]=0; CHECK(chill_temp10(raw,&t) && t < -600 && t > -760);
    raw[0]=0; raw[1]=0; CHECK(!chill_temp10(raw,&t));

    /* never write before the settings were read, or to unknown firmware */
    chill_init(&c);
    CHECK(ERR(cmd(&c,"FAN 1 50",now))); CHECK(!chill_poll(&c,now,p));
    chill_connect(&c,0x321,now);
    CHECK(ERR(cmd(&c,"FAN 1 50",now))); CHECK(!chill_poll(&c,now,p));
    feed(&c,now); CHECK(!chill_poll(&c,now,p));       /* reading sends nothing */
    chill_connect(&c,0x400,now); feed(&c,now);
    CHECK(ERR(cmd(&c,"FAN 1 50",now))); CHECK(!chill_poll(&c,now,p));

    /* one change keeps every other setting */
    chill_connect(&c,0x321,now); feed(&c,now);
    CHECK(OK(cmd(&c,"fan 3 50",now))); CHECK(chill_poll(&c,now,p));
    { static const u8 want[24]={7,75,75,50,75,0xC8,0,0, 8,25,25,0,0,0xA7,0x8C,0x59, 9,0x7B};
      CHECK(memcmp(p+48,want,24)==0); }
    for (i = 0; i < 6; i++) CHECK(p[i*8]==i+1);
    CHECK(p[17]==0 && p[18]==' ' && p[41]==0);
    CHECK(!chill_poll(&c,now+100,p));                 /* waits before resend */
    { u8 sent[CHILL_OUT]; memcpy(sent,p,sizeof sent);
      echo(&c,sent,now+50); chill_sent(&c,now+1200);  /* reported before it had gone */
      CHECK(!chill_poll(&c,now+1300,p) && c.dirty);
      CHECK(!chill_poll(&c,now+3600,p)); CHECK(chill_poll(&c,now+3700,p));
      echo(&c,sent,now+3900); CHECK(!chill_poll(&c,now+3950,p) && c.dirty);
      CHECK(!chill_poll(&c,now+5200,p) && c.dirty);     /* silence confirms nothing */
      echo(&c,sent,now+5300); CHECK(!chill_poll(&c,now+5350,p)); }
    CHECK(!c.dirty && !c.sync_failed);
    CHECK(!chill_poll(&c,now+60000,p));               /* no repeats afterwards */

    /* a controller that ignores us: stop trying and say so */
    now = 100000; feed(&c,now);
    CHECK(OK(cmd(&c,"HEAT 2 10",now)));
    for (i = t = 0; i < 130; i++) { t += chill_poll(&c,now+i*100,p); }
    CHECK(t == 4); CHECK(c.sync_failed && !c.dirty);

    /* a controller that takes the fans for one report, then drops them */
    now = 150000; chill_connect(&c,0x321,now); feed(&c,now);
    CHECK(OK(cmd(&c,"FAN ALL 100",now)));
    { u8 off[CHILL_OUT]; int sent = -1;
      for (i = t = 0; i < 130; i++) {
        if (chill_poll(&c,now+i*100,p)) { t++; sent = i; memcpy(off,p,sizeof off); memset(off+49,0,4); }
        else if (sent >= 0) echo(&c, i <= sent+2 ? p : off, now+i*100);
        CHECK(c.dirty || c.sync_failed);              /* never "confirmed" */
      }
      CHECK(t == 4 && c.sync_failed); }

    /* bad input is refused and changes nothing */
    now = 200000; chill_connect(&c,0x321,now); feed(&c,now);
    { static const char *bad[]={"FAN 1 101","FAN 0 50","FAN 5 50","FAN 1 -1","FAN 1","FAN 1 5x","FAN 1 99999",
        "HEAT ALL 101","HEAT 1 2 3","LIMIT 0 0 10","LIMIT 5 0 10","LIMIT -51 0 10","LIMIT 0 10","LIGHT 101","LIGHT",
        "CONTRAST -1","TEXT 3 hi","TEXT 1 123456789012345678901","FAILSAFE 1 50","FAILSAFE 10 101","NOPE","FAN 1 2 3 4 5 6"};
      for (i = 0; i < (int)(sizeof bad/sizeof *bad); i++) { CHECK(ERR(cmd(&c,bad[i],now))); CHECK(!chill_poll(&c,now,p)); } }

    CHECK(OK(cmd(&c,"LIMIT -20 -5 15",now))); CHECK(c.want.limit[0]==chill_c2set(-20));
    CHECK(OK(cmd(&c,"CONTRAST 80",now))); CHECK(c.want.contrast==16);
    CHECK(OK(cmd(&c,"TEXT 2  two  gaps",now))); CHECK(memcmp(c.text[1]," two  gaps          ",20)==0);
    chill_packet(&c,p); CHECK(p[24]==4 && p[25]==' ' && p[26]=='t');

    /* a pulled controller gives up pending changes; reconnect reads afresh */
    CHECK(OK(cmd(&c,"FAN ALL 90",now))); chill_disconnect(&c); CHECK(!chill_poll(&c,now,p));
    chill_connect(&c,0x321,now); feed(&c,now); CHECK(c.want.fan[0]==75 && !chill_poll(&c,now,p));

    /* stale data blocks writes */
    CHECK(ERR(cmd(&c,"FAN 1 20",now+4000)));

    /* fail-safe: fires once, heaters untouched, any command clears it */
    now = 300000; feed(&c,now);
    CHECK(OK(cmd(&c,"FAILSAFE 10 100",now))); CHECK(!chill_poll(&c,now+9999,p));
    CHECK(chill_poll(&c,now+10000,p)); CHECK(p[49]==100 && p[52]==100 && p[57]==25);
    echo(&c,p,now+10100); CHECK(!chill_poll(&c,now+10150,p)); echo(&c,p,now+11150); CHECK(!chill_poll(&c,now+11200,p) && !c.dirty); CHECK(!chill_poll(&c,now+30000,p));
    cmd(&c,"STATUS",now+11200); CHECK(strstr(o,"FAILSAFE 10 100 TRIPPED")!=0);
    cmd(&c,"STATUS",now+11200); CHECK(strstr(o,"TRIPPED")==0);

    /* serial input: CRLF, backspace, noise, over-long line, then recovery */
    { const char *s="VEX\bR\r\n"; o[0]=0; for(;*s;s++) chill_char(&c,*s,now,pr,0); CHECK(strcmp(o,"CHILLBRIDGE 1\r\nOK\r\n")==0);
      o[0]=0; for(i=0;i<200;i++) chill_char(&c,'A',now,pr,0); chill_char(&c,'\r',now,pr,0); CHECK(strcmp(o,"ERR line too long\r\n")==0);
      o[0]=0; for(s="V\001ER\r";*s;s++) chill_char(&c,*s,now,pr,0); CHECK(strstr(o,"OK\r\n")!=0); }


    if (argc > 1) {     /* reports captured from a real controller */
        FILE *f=fopen(argv[1],"r"); char ln[400]; int rows=0, recs=0, maxt=0; 
        CHECK(f!=0); chill_connect(&c,0x321,0);
        while (f && fgets(ln,sizeof ln,f)) {
            u8 b[41]; char *q=ln; double sec; int k=0,n; unsigned x;
            sscanf(q,"%lf%n",&sec,&n); q+=n;
            while (k<41 && sscanf(q,"%x%n",&x,&n)==1) { b[k++]=(u8)x; q+=n; }
            CHECK(k==41 && b[0]==0);
            for (i=1;i<41;i+=8) { CHECK(b[i]>=1&&b[i]<=5); chill_record(&c,b+i,(u32)(sec*1000)); recs++; }
            if (c.tacho[3]>maxt) maxt=c.tacho[3];
            rows++;
        }
        cmd(&c,"STATUS",c.last_rx);
        printf("real capture: %d reports, %d records, peak tacho 4 = %d, last status:\n%s",rows,recs,maxt,o);
        CHECK(rows>300); CHECK(strstr(o,"LIMIT -10 0 20")!=0); CHECK(strstr(o,"TEMP -- -- -- -- --")!=0); CHECK(maxt>=90&&maxt<=97);
    }
    printf("%d checks, %d failed\n",checks,fails);
    return fails!=0;
}
