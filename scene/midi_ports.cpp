#include "midi_ports.hpp"
#include "midi.hpp"
#include <QSettings>
#ifdef STUDIO_ALSA_MIDI
#include <alsa/asoundlib.h>
#elif defined(STUDIO_RTMIDI)
#if __has_include(<RtMidi.h>)
#include <RtMidi.h>
#else
#include <rtmidi/RtMidi.h>
#endif
#endif

namespace studio_midi {
#ifdef STUDIO_RTMIDI
static QString portLabel(RtMidi &device,unsigned index) {
    return QString("%1 · %2").arg(index).arg(QString::fromStdString(device.getPortName(index)));
}
static int portIndex(RtMidi &device,const QString &label) {
    bool ok=false;
    const auto index=label.section(' ',0,0).toUInt(&ok);
    return ok && index<device.getPortCount() && portLabel(device,index)==label?int(index):-1;
}
#endif
struct Ports::Impl {
#ifdef STUDIO_ALSA_MIDI
    snd_seq_t *seq=nullptr;
    snd_midi_event_t *decoder=nullptr,*encoder=nullptr;
    int port=-1;
    bool output=false;
    Impl() {
        if(snd_seq_open(&seq,"default",SND_SEQ_OPEN_DUPLEX,SND_SEQ_NONBLOCK)<0) {seq=nullptr;return;}
        snd_seq_set_client_name(seq,"Pico Scene Studio");
        if(snd_midi_event_new(1024,&decoder)<0 || snd_midi_event_new(1024,&encoder)<0) return;
        snd_midi_event_no_status(decoder,1);
        port=snd_seq_create_simple_port(seq,"Audio Studio",SND_SEQ_PORT_CAP_WRITE|SND_SEQ_PORT_CAP_READ,
                                       SND_SEQ_PORT_TYPE_APPLICATION|SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    }
    ~Impl() {
        if(decoder) snd_midi_event_free(decoder);
        if(encoder) snd_midi_event_free(encoder);
        if(seq) snd_seq_close(seq);
    }
#elif defined(STUDIO_RTMIDI)
    std::unique_ptr<RtMidiIn> in;
    std::unique_ptr<RtMidiOut> out;
    std::vector<unsigned char> bytes;
#endif
};
Ports::Ports()=default;
Ports::~Ports() {panic();}

QString resolveInput(const QJsonArray &inputs,const QString &saved) {
    if(saved.isEmpty() || saved=="virtual") return "virtual";
    if(inputs.contains(saved)) return saved;
    // Port indices can change after a reboot. Only follow a unique name.
    const auto name=saved.section(" · ",1);
    QString match;
    for(const auto &v:inputs) if(!name.isEmpty() && v.toString().section(" · ",1)==name) {
        if(!match.isEmpty()) return "virtual";
        match=v.toString();
    }
    return match.isEmpty()?QStringLiteral("virtual"):match;
}
static constexpr auto inputSetting="midi/preferredInput";
QString rememberInput(const QJsonArray &inputs,const QString &label) {
    if(label!="virtual" && !inputs.contains(label)) return "Choose an exact input from midi.ports or virtual.";
    QSettings settings("PicoGameEngine","SceneStudio");
    settings.setValue(inputSetting,label);
    settings.sync();
    return settings.status()==QSettings::NoError?QString():"Cannot save the MIDI input preference.";
}

QJsonObject ports() {
    QJsonArray inputs,outputs;
    QString backend="No live backend in this build";
#ifdef STUDIO_ALSA_MIDI
    backend="ALSA sequencer unavailable";
    snd_seq_t *seq=nullptr;
    if(snd_seq_open(&seq,"default",SND_SEQ_OPEN_DUPLEX,SND_SEQ_NONBLOCK)>=0) {
        backend="ALSA";
        snd_seq_client_info_t *client;
        snd_seq_port_info_t *port;
        snd_seq_client_info_alloca(&client);
        snd_seq_port_info_alloca(&port);
        snd_seq_client_info_set_client(client,-1);
        while(snd_seq_query_next_client(seq,client)>=0) {
            int id=snd_seq_client_info_get_client(client);
            if(!id || id==snd_seq_client_id(seq)) continue;
            snd_seq_port_info_set_client(port,id);
            snd_seq_port_info_set_port(port,-1);
            while(snd_seq_query_next_port(seq,port)>=0) {
                unsigned caps=snd_seq_port_info_get_capability(port);
                QString label=QString("%1:%2 · %3").arg(id).arg(snd_seq_port_info_get_port(port))
                    .arg(QString::fromUtf8(snd_seq_port_info_get_name(port)));
                if((caps&SND_SEQ_PORT_CAP_SUBS_READ) && (caps&SND_SEQ_PORT_CAP_READ)) inputs.append(label);
                if((caps&SND_SEQ_PORT_CAP_SUBS_WRITE) && (caps&SND_SEQ_PORT_CAP_WRITE)) outputs.append(label);
            }
        }
        snd_seq_close(seq);
    }
#elif defined(STUDIO_RTMIDI)
    try {
        RtMidiIn in;
        RtMidiOut out;
        for(unsigned i=0,n=in.getPortCount();i<n;++i) inputs.append(portLabel(in,i));
        for(unsigned i=0,n=out.getPortCount();i<n;++i) outputs.append(portLabel(out,i));
        backend="RtMidi";
    } catch(const std::exception &) {
        inputs={};outputs={};backend="RtMidi unavailable";
    }
#endif
    const auto saved=QSettings("PicoGameEngine","SceneStudio").value(inputSetting,"virtual").toString();
    return {{"backend",backend},{"inputs",inputs},{"outputs",outputs},
            {"preferredInput",saved},{"availableInput",resolveInput(inputs,saved)}};
}

QString Ports::connect(const QString &input,const QString &output) {
    panic();state.reset();
    if(input.isEmpty() && output.isEmpty()) return {};
#ifdef STUDIO_ALSA_MIDI
    auto next=std::make_unique<Impl>();
    if(next->port<0) return "Cannot open the ALSA sequencer.";
    auto address=[](QString text){return text.section(' ',0,0).toLatin1();};
    snd_seq_addr_t addr;
    if(!input.isEmpty() && (snd_seq_parse_address(next->seq,&addr,address(input))<0 ||
       snd_seq_connect_from(next->seq,next->port,addr.client,addr.port)<0)) return "Cannot connect MIDI input.";
    if(!output.isEmpty() && (snd_seq_parse_address(next->seq,&addr,address(output))<0 ||
       snd_seq_connect_to(next->seq,next->port,addr.client,addr.port)<0)) return "Cannot connect MIDI output.";
    next->output=!output.isEmpty();
    state=std::move(next);
    return {};
#elif defined(STUDIO_RTMIDI)
    try {
        auto next=std::make_unique<Impl>();
        if(!input.isEmpty()) {
            next->in=std::make_unique<RtMidiIn>(RtMidi::UNSPECIFIED,"Pico Scene Studio",4096);
            const int index=portIndex(*next->in,input);
            if(index<0) return "MIDI input changed. Refresh ports.";
            next->in->ignoreTypes(false,false,true);
            next->in->openPort(index,"Studio input");
            if(!next->in->isPortOpen()) return "Cannot connect MIDI input.";
        }
        if(!output.isEmpty()) {
            next->out=std::make_unique<RtMidiOut>();
            const int index=portIndex(*next->out,output);
            if(index<0) return "MIDI output changed. Refresh ports.";
            next->out->openPort(index,"Studio output");
            if(!next->out->isPortOpen()) return "Cannot connect MIDI output.";
        }
        state=std::move(next);
        return {};
    } catch(const std::exception &) {return "Cannot open RtMidi port. Refresh ports.";}
#else
    return "No live MIDI backend in this build.";
#endif
}

bool Ports::subscribed(const QString &input) const {
#ifdef STUDIO_ALSA_MIDI
    if(!state || input.isEmpty()) return false;
    snd_seq_addr_t sender;
    if(snd_seq_parse_address(state->seq,&sender,input.section(' ',0,0).toLatin1())<0) return false;
    snd_seq_addr_t dest{static_cast<unsigned char>(snd_seq_client_id(state->seq)),static_cast<unsigned char>(state->port)};
    snd_seq_port_subscribe_t *subscription;
    snd_seq_port_subscribe_alloca(&subscription);
    snd_seq_port_subscribe_set_sender(subscription,&sender);
    snd_seq_port_subscribe_set_dest(subscription,&dest);
    return snd_seq_get_port_subscription(state->seq,subscription)>=0;
#elif defined(STUDIO_RTMIDI)
    try {
        return state && state->in && state->in->isPortOpen() && portIndex(*state->in,input)>=0;
    } catch(const std::exception &) {return false;}
#else
    Q_UNUSED(input);
    return false;
#endif
}

QByteArray Ports::receive() {
#ifdef STUDIO_ALSA_MIDI
    if(!state) return {};
    snd_seq_event_t *e=nullptr;
    for(int i=0;i<128 && snd_seq_event_input(state->seq,&e)>=0 && e;++i) {
        unsigned char bytes[256];
        const long size=snd_midi_event_decode(state->decoder,bytes,sizeof(bytes),e);
        snd_seq_free_event(e);
        if(size>0) return QByteArray(reinterpret_cast<char*>(bytes),size);
    }
#elif defined(STUDIO_RTMIDI)
    if(state && state->in) try {
        auto &data=state->bytes;
        state->in->getMessage(&data);
        if(!data.empty() && data.size()<=256)
            return QByteArray(reinterpret_cast<const char*>(data.data()),qsizetype(data.size()));
    } catch(const std::exception &) {state->in.reset();}
#endif
    return {};
}
bool Ports::send(const QByteArray &data) {
#ifdef STUDIO_ALSA_MIDI
    if(!state || !state->output || data.isEmpty()) return false;
    snd_seq_event_t event;
    snd_seq_ev_clear(&event);
    snd_midi_event_reset_encode(state->encoder);
    if(snd_midi_event_encode(state->encoder,reinterpret_cast<const unsigned char*>(data.constData()),data.size(),&event)!=data.size()
       || event.type==SND_SEQ_EVENT_NONE) return false;
    snd_seq_ev_set_source(&event,state->port);
    snd_seq_ev_set_subs(&event);
    snd_seq_ev_set_direct(&event);
    return snd_seq_event_output_direct(state->seq,&event)>=0;
#elif defined(STUDIO_RTMIDI)
    if(!state || !state->out || data.isEmpty()) return false;
    try {
        state->out->sendMessage(reinterpret_cast<const unsigned char*>(data.constData()),size_t(data.size()));
        return true;
    } catch(const std::exception &) {return false;}
#else
    return false;
#endif
}
void Ports::panic() {
    if(!state) return;
    for(int channel=0;channel<16;++channel)
        for(int controller:{64,123,120}) send(QByteArray(1,char(176+channel))+char(controller)+char(0));
}
}
