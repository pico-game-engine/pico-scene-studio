// Temporary sequencer ports for check_alsa.py. No physical port names or connections.
#include <alsa/asoundlib.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "ALSA fixture failed at line %d\n", __LINE__); exit(1); } } while (0)

static long long us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec*1000000+t.tv_nsec/1000;
}

int main(void){
    snd_seq_t *s;
    CHECK(snd_seq_open(&s,"default",SND_SEQ_OPEN_DUPLEX,SND_SEQ_NONBLOCK)==0);
    snd_seq_set_client_name(s,"Studio validation");
    int src=snd_seq_create_simple_port(s,"Beat Foundry source",SND_SEQ_PORT_CAP_READ|SND_SEQ_PORT_CAP_SUBS_READ,SND_SEQ_PORT_TYPE_APPLICATION);
    int dst=snd_seq_create_simple_port(s,"Beat Foundry sink",SND_SEQ_PORT_CAP_WRITE|SND_SEQ_PORT_CAP_SUBS_WRITE,SND_SEQ_PORT_TYPE_APPLICATION);
    CHECK(src>=0 && dst>=0);
    snd_midi_event_t *decoder,*encoder;
    CHECK(snd_midi_event_new(1024,&decoder)==0 && snd_midi_event_new(1024,&encoder)==0);
    snd_midi_event_no_status(decoder,1);
    setbuf(stdout,NULL);
    printf("%d %d %d\n",snd_seq_client_id(s),src,dst);
    char line[128];
    while(fgets(line,sizeof line,stdin)) {
        unsigned char buf[256];
        if(!strncmp(line,"read",4)) {
            snd_seq_event_t *event=NULL;
            while(snd_seq_event_input(s,&event)>=0 && event) {
                int n=snd_midi_event_decode(decoder,buf,sizeof buf,event);
                if(n>0) {
                    for(int i=0;i<n;i++) printf("%02x",buf[i]);
                    printf(" ");
                }
                snd_seq_free_event(event);
                event=NULL;
            }
            printf("\n");
        } else if(!strncmp(line,"restore",7)) {
            src=snd_seq_create_simple_port(s,"Beat Foundry source",SND_SEQ_PORT_CAP_READ|SND_SEQ_PORT_CAP_SUBS_READ,SND_SEQ_PORT_TYPE_APPLICATION);
            CHECK(src>=0);
            printf("%d\n",src);
        } else if(!strncmp(line,"drop",4)) {
            CHECK(!snd_seq_delete_simple_port(s,src));
            printf("removed\n");
        } else {
            int n=0;
            while (line[2*n] && line[2*n+1] && sscanf(line+2*n,"%2hhx",buf+n)==1) n++;
            snd_seq_event_t e;
            snd_seq_ev_clear(&e);
            snd_midi_event_reset_encode(encoder);
            CHECK(snd_midi_event_encode(encoder,buf,n,&e)==n);
            snd_seq_ev_set_source(&e,src);
            snd_seq_ev_set_subs(&e);
            snd_seq_ev_set_direct(&e);
            long long start=us();
            CHECK(snd_seq_event_output_direct(s,&e)>=0);
            printf("%lld\n",start);
        }
    }
    snd_midi_event_free(encoder);
    snd_midi_event_free(decoder);
    snd_seq_close(s);
}
