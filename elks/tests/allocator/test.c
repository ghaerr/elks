/* Host harness: production allocator functions are extracted by run.py.
 * No emulated far memory, GDT, kernel heap or target ABI is claimed here. */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linuxmt/list.h>
typedef uint8_t byte_t;
typedef uint32_t selext_t;
typedef uint16_t word_t;
typedef uint16_t seg_t;
typedef uint16_t segext_t;
#ifdef CONFIG_286_PMODE
typedef uint32_t SELEXT_T;
#define BASE(s) ((s)->addr)
#define MODE "protected-address core"
#else
typedef uint16_t SELEXT_T;
#define BASE(s) ((s)->base)
#define MODE "real-address core"
#endif
#include "allocator-types.h"
#define SEG_MIN_SIZE 1
#define HEAP_TAG_SEG 0
#define HEAP_TAG_CLEAR 0
#define INITPROC
#define structof(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define seg_pm_attach(s,t) 1
#define seg_pm_detach(s)
static list_s _seg_all, _seg_free;
static unsigned descriptors, cases;
static void *heap_alloc(size_t n, int flags) {
    void *p = calloc(1,n); (void)flags;
    if (!p) abort();
    descriptors++; return p;
}
static void heap_free(void *p) { descriptors--; free(p); }
void seg_free(segment_s *);
#include "allocator-core.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%s:%d: %s (%s, case %u)\n",__FILE__,__LINE__,#x,MODE,cases); exit(1); } } while(0)
static uint32_t total;
static void reset(void) {
    list_s *p, *n;
    if (_seg_all.next) for(p=_seg_all.next;p!=&_seg_all;p=n) {
        n=p->next;heap_free(structof(p,segment_s,all));
    }
    CHECK(descriptors==0);
    list_init(&_seg_all);list_init(&_seg_free);total=0;cases++;
}
static void region(SELEXT_T base, SELEXT_T size) { seg_add(base,base+size);total+=size; }
static void verify(void) {
    list_s *p,*q;unsigned count=0, nf=0;uint32_t sum=0;
    for(p=_seg_all.next;p!=&_seg_all;p=p->next) {
        segment_s *s=structof(p,segment_s,all);unsigned occurrences=0;
        CHECK(++count<=descriptors);CHECK(p->next->prev==p && p->prev->next==p);
        CHECK(s->size>0);sum+=s->size;
        for(q=p->next;q!=&_seg_all;q=q->next) {
            segment_s *t=structof(q,segment_s,all);
            CHECK((uint32_t)BASE(s)+s->size<=BASE(t) || (uint32_t)BASE(t)+t->size<=BASE(s));
        }
        for(q=_seg_free.next;q!=&_seg_free;q=q->next) {
            CHECK(q->next->prev==q && q->prev->next==q);
            if(q==&s->free)occurrences++;
        }
        CHECK(occurrences==(s->flags==SEG_FLAG_FREE));
        if(s->flags==SEG_FLAG_FREE)nf++;
    }
    CHECK(sum==total && count==descriptors);
    count=0;for(p=_seg_free.next;p!=&_seg_free;p=p->next)CHECK(++count<=nf);
    CHECK(count==nf);
}
static segment_s *allocate(unsigned size, int aligned) {
    segment_s *s=seg_alloc(size,aligned?SEG_FLAG_ALIGN1K:0);
    if(s) { CHECK(s->size==size);CHECK(s->ref_count==1);if(aligned)CHECK((BASE(s)&63)==0); }
    verify();return s;
}
static void alignment_cases(void) {
    unsigned a,b,reverse;
    for(a=0;a<64;a++)for(b=0;b<64;b++)for(reverse=0;reverse<2;reverse++) {
        segment_s *s;reset();
        if(reverse) {region(0x1000+b,0x2000);region(0xc800+a,0x780);}
        else {region(0xc800+a,0x780);region(0x1000+b,0x2000);}
        s=allocate(0x400,1);CHECK(s);CHECK(BASE(s)==((0xc800+a+63)&~63));
        seg_put(s);verify();
    }
}
static void special_cases(void) {
    segment_s *s,*t;reset();region(0x1001,64+63);
    s=allocate(64,1);CHECK(s && BASE(s)==0x1040);CHECK(!allocate(64,1));
    seg_get(s);CHECK(s->ref_count==2);seg_put(s);CHECK(s->ref_count==1);seg_put(s);verify();
    reset();region(0x1000,128);s=allocate(128,1);CHECK(s && descriptors==1);seg_put(s);verify();
    reset();region(0x1000,100);region(0x2000,80);s=allocate(79,0);CHECK(s && BASE(s)==0x2000);
    t=allocate(100,0);CHECK(t);CHECK(!allocate(2,0));seg_free(s);seg_free(t);verify();
#ifdef CONFIG_286_PMODE
    reset();region(0x120001,0x800);s=allocate(0x400,1);CHECK(s && BASE(s)==0x120040);seg_free(s);verify();
#endif
}
static uint32_t seed=0x28314;
static uint32_t rnd(void) {seed=seed*1664525u+1013904223u;return seed;}
static void lifecycle(void) {
    segment_s *slots[32]={0};unsigned i,j;reset();region(0x1000,0x4000);region(0xc800,0x800);region(0xd800,0x800);
    for(i=0;i<20000;i++) {
        j=(rnd()>>16)%32;
        if(slots[j]) {seg_put(slots[j]);slots[j]=0;}
        else slots[j]=allocate(1+(rnd()>>16)%512,(rnd()>>16)&1);
        verify();
    }
    for(j=0;j<32;j++)if(slots[j])seg_put(slots[j]);
    verify();CHECK(descriptors==3);
}
int main(int argc,char **argv) {
    segment_s *s;(void)argv;reset();region(0xc814,0x7ec);region(0x1000,0x4000);
    s=seg_alloc(0x400,SEG_FLAG_ALIGN1K);CHECK(s);
    printf("%s: requested 16384 bytes, got %lu bytes at %lx\n",MODE,(unsigned long)s->size*16,(unsigned long)BASE(s)*16);
    CHECK(s->size==0x400 && BASE(s)==0xc840);verify();seg_put(s);verify();
    if(argc==1){alignment_cases();special_cases();lifecycle();}
    reset();printf("PASS %s: %u cases; descriptor balance clean\n",MODE,cases-1);return 0;
}
