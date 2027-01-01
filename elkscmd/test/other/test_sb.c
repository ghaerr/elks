/* Sound Blaster OSS ioctl/write/sync regression test.
 * Usage: test_sb [steady|late|short]
 * late deliberately inserts a one-second producer gap before block 6.
 * Expected underruns: 0 for steady/short, 1 for late.
 */
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/audio.h>
#include <sys/time.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static unsigned char pcm[4096];
static unsigned long ms(void)
{
    struct timeval tv;
    if(gettimeofday(&tv,0)<0) exit(2);
    return (unsigned long)tv.tv_sec*1000UL+tv.tv_usec/1000UL;
}
static int fail(int fd,const char *why)
{
    perror(why);
    if(fd>=0)close(fd);
    return 1;
}
int main(int argc,char **argv)
{
    int late=argc==2&&!strcmp(argv[1],"late"), fd,i,j,ret;
    int short_run=argc==2&&!strcmp(argv[1],"short");
    int blocks=late?12:short_run?6:52;
    int32_t v,rate=11025,block=0;
    unsigned long maxwrite=0,start,t,after,idle,waitmax=0;
    struct audio_errinfo stats;
    if(argc>2 || (argc==2 && !late && !short_run && strcmp(argv[1],"steady"))) {
        fprintf(stderr,"usage: test_sb [steady|late|short]\n");
        return 2;
    }
    fd=open("/dev/dsp",O_WRONLY);
    if(fd<0) return fail(fd,"open");
    v=DSP_FMT_U8;
    if(ioctl(fd,SNDCTL_DSP_SETFMT,&v)<0 || v!=DSP_FMT_U8) return fail(fd,"fmt");
    v=1;
    if(ioctl(fd,SNDCTL_DSP_CHANNELS,&v)<0 || v!=1) return fail(fd,"channels");
    if(ioctl(fd,SNDCTL_DSP_SPEED,&rate)<0 || rate<10000 || rate>12000) return fail(fd,"speed");
    if(ioctl(fd,SNDCTL_DSP_GETBLKSIZE,&block)<0 || block!=4096) return fail(fd,"block");
    printf("RAW rate=%ld block=%ld mode=%s\n",(long)rate,(long)block,late?"late":short_run?"short":"steady");
    fflush(stdout);
    start=ms();idle=start;
    for(i=0;i<blocks;++i) {
        /* Silence plus a brief, nonmusical alternating polarity marker,
           varying width each block; no external samples or composition. */
        memset(pcm,128,sizeof(pcm));
        for(j=0;j<64+4*i;++j) pcm[j]=(j&1)?168:88;
        if(late && i==6) sleep(1);
        t=ms();
        if(t-idle>waitmax)waitmax=t-idle;
        ret=write(fd,pcm,sizeof(pcm));
        after=ms();
        if(ret!=sizeof(pcm))return fail(fd,"write");
        if(after-t>maxwrite)maxwrite=after-t;
        idle=after;
    }
    t=ms();
    if(ioctl(fd,SNDCTL_DSP_SYNC,0)<0)return fail(fd,"sync");
    after=ms();
    memset(&stats,0,sizeof(stats));
    if(ioctl(fd,SNDCTL_DSP_GETERROR,&stats)<0)return fail(fd,"stats");
    printf("RAWRESULT blocks=%d bytes=%lu total_ms=%lu max_write_ms=%lu max_gap_ms=%lu drain_ms=%lu underruns=%lu\n",
        blocks,(unsigned long)blocks*4096,after-start,maxwrite,waitmax,after-t,(unsigned long)stats.play_underruns);
    if(close(fd))return fail(-1,"close");
    if(stats.play_underruns!=(unsigned long)late) {
        fprintf(stderr,"unexpected underrun count (expected %d)\n",late);
        return 1;
    }
    return 0;
}
