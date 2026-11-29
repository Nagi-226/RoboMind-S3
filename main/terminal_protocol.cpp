#include "terminal_protocol.h"
#include <cstdio>
#include <cstring>
#include <limits>

namespace terminal {
namespace {
int hex(char c){if(c>='0'&&c<='9')return c-'0';if(c>='a'&&c<='f')return c-'a'+10;if(c>='A'&&c<='F')return c-'A'+10;return -1;}
bool percent(const char* p,size_t n,char* out,size_t cap){
    size_t k=0;
    for(size_t i=0;i<n;++i){
        unsigned char c=static_cast<unsigned char>(p[i]);
        if(c=='%'){
            if(i+2>=n)return false;
            const int a=hex(p[i+1]),b=hex(p[i+2]);if(a<0||b<0)return false;
            c=static_cast<unsigned char>(a*16+b);i+=2;
        }
        if(c==0||k+1>=cap)return false;
        out[k++]=static_cast<char>(c);
    }
    out[k]=0;return valid_utf8(out);
}
bool number(const char* p,uint64_t* out){
    if(!*p)return false;
    uint64_t v=0;
    for(;*p;++p){if(*p<'0'||*p>'9')return false;const auto digit=static_cast<unsigned>(*p-'0');
        if(v>(std::numeric_limits<uint64_t>::max()-digit)/10)return false;
        v=v*10+digit;}
    *out=v;return true;
}
bool identifier(const char* p){
    if(!*p)return false;
    for(;*p;++p)if(!((*p>='0'&&*p<='9')||(*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||*p=='-'||*p=='_'||*p=='.'))return false;
    return true;
}
bool value(const char* payload,const char* key,char* out,size_t cap){
    const size_t kn=std::strlen(key);bool found=false;
    for(const char* p=payload;*p;){
        const char* end=std::strchr(p,';');if(!end)end=p+std::strlen(p);
        const char* eq=static_cast<const char*>(std::memchr(p,'=',static_cast<size_t>(end-p)));
        if(!eq)return false;
        if(static_cast<size_t>(eq-p)==kn&&std::memcmp(p,key,kn)==0){
            if(found||!percent(eq+1,static_cast<size_t>(end-eq-1),out,cap))return false;
            found=true;
        }
        p=*end?end+1:end;
    }
    return found;
}
size_t wrap(char* output,size_t cap,const char* topic,const char* payload,uint32_t now){
    if(cap<5)return 0;
    const int n=std::snprintf(output+4,cap-4,"1|event|at_least_once|%lu|%lu|30000|robomind-s3|console|%s|terminal|%s",
        static_cast<unsigned long>(now),static_cast<unsigned long>(now),topic,payload);
    if(n<1||static_cast<size_t>(n)>=cap-4)return 0;
    const auto length=static_cast<uint32_t>(n);
    output[0]=static_cast<char>(length>>24);output[1]=static_cast<char>(length>>16);
    output[2]=static_cast<char>(length>>8);output[3]=static_cast<char>(length);
    return static_cast<size_t>(n)+4;
}
}
bool valid_utf8(const char* text){
    const auto* p=reinterpret_cast<const unsigned char*>(text);
    while(*p){
        uint32_t cp=*p++;unsigned need=0;uint32_t minimum=0;
        if(cp<0x80){if(cp<0x20&&cp!='\n'&&cp!='\t'&&cp!='\r')return false;continue;}
        if(cp>=0xc2&&cp<=0xdf){cp&=0x1f;need=1;minimum=0x80;}
        else if(cp>=0xe0&&cp<=0xef){cp&=0xf;need=2;minimum=0x800;}
        else if(cp>=0xf0&&cp<=0xf4){cp&=7;need=3;minimum=0x10000;}else return false;
        for(unsigned i=0;i<need;++i){if((*p&0xc0)!=0x80)return false;cp=(cp<<6)|(*p++&0x3f);}
        if(cp<minimum||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
    }
    return true;
}
bool valid_action(const char* action){
    const char* actions[]={"home","inbox","ppm","link","device","detail","next","previous","read","scroll_down","scroll_up","lang_zh","lang_en","immersion","immersion_dragon","immersion_claude","immersion_nagi","terminal","audio_test","stop_speech","volume_10","volume_20","volume_30","volume_40","volume_50"};
    for(const char* allowed:actions)if(!std::strcmp(action,allowed))return true;
    return false;
}
bool valid_query(const char* kind){return kind&&(!std::strcmp(kind,"perception")||!std::strcmp(kind,"link")||!std::strcmp(kind,"device"));}
Kind decode(char* frame,size_t size,Message* message,ProjectState* project,Navigation* navigation,Query* query,Assistant* assistant){
    if(!frame||!size||size>kFrameMax||std::memchr(frame,0,size))return Kind::Invalid;
    char* fields[11]{};size_t count=1;fields[0]=frame;
    char* write=frame;bool escaped=false;
    for(size_t i=0;i<size;++i){const char c=frame[i];
        if(escaped){*write++=c;escaped=false;}
        else if(c=='\\')escaped=true;
        else if(c=='|'){if(count==11)return Kind::Invalid;*write++=0;fields[count++]=write;}
        else *write++=c;
    }
    if(escaped||count!=11)return Kind::Invalid;
    *write=0;
    uint64_t version=0,seq=0,ts=0,ttl=0;
    if(!number(fields[0],&version)||version!=1||!number(fields[3],&seq)||!number(fields[4],&ts)||
       !number(fields[5],&ttl)||ttl==0||ttl>300000)return Kind::Invalid;
    if(std::strcmp(fields[1],"event")&&std::strcmp(fields[1],"control"))return Kind::Invalid;
    if(std::strcmp(fields[2],"best_effort")&&std::strcmp(fields[2],"at_least_once"))return Kind::Invalid;
    if(std::strcmp(fields[7],"robomind-s3"))return Kind::Invalid;
    if(!std::strncmp(fields[8],"ui/assistant_",13)||!std::strncmp(fields[8],"ui/audio_",9)){
        if(!assistant||std::strcmp(fields[6],"console"))return Kind::Invalid;
        *assistant=Assistant{};
        if(!value(fields[10],"id",assistant->id,sizeof(assistant->id))||!identifier(assistant->id))return Kind::Invalid;
        if(!std::strcmp(fields[8],"ui/assistant_state")){
            if(!value(fields[10],"state",assistant->kind,sizeof(assistant->kind))||
               (std::strcmp(assistant->kind,"thinking")&&std::strcmp(assistant->kind,"idle")&&std::strcmp(assistant->kind,"error")))return Kind::Invalid;
            if(!value(fields[10],"text",assistant->text,sizeof(assistant->text)))return Kind::Invalid;
            return Kind::Assistant;
        }
        if(!std::strcmp(fields[8],"ui/audio_cancel")){std::strcpy(assistant->kind,"cancel");return Kind::Assistant;}
        char numeric[24];uint64_t sequence=0;
        if(!value(fields[10],"seq",numeric,sizeof(numeric))||!number(numeric,&sequence)||sequence>1000000)return Kind::Invalid;
        assistant->sequence=static_cast<uint32_t>(sequence);
        const bool queue=!std::strcmp(fields[8],"ui/audio_queue");
        if(queue||!std::strcmp(fields[8],"ui/audio_start")){
            uint64_t bytes=0;
            if(sequence>255||!value(fields[10],"bytes",numeric,sizeof(numeric))||!number(numeric,&bytes)||!bytes||bytes>1280000||bytes%2||
               !value(fields[10],"text",assistant->text,sizeof(assistant->text))||!*assistant->text)return Kind::Invalid;
            assistant->bytes=static_cast<uint32_t>(bytes);std::strcpy(assistant->kind,queue?"queue":"start");return Kind::Assistant;
        }
        if(!std::strcmp(fields[8],"ui/audio_chunk")){
            uint64_t segment=0;
            if(!value(fields[10],"segment",numeric,sizeof(numeric))||!number(numeric,&segment)||segment>255)return Kind::Invalid;
            assistant->segment=static_cast<uint32_t>(segment);
            if(!value(fields[10],"data",assistant->data,sizeof(assistant->data)))return Kind::Invalid;
            const size_t n=std::strlen(assistant->data);if(!n||n%4)return Kind::Invalid;
            const size_t padding=assistant->data[n-1]=='='?(assistant->data[n-2]=='='?2:1):0;
            const size_t decoded=n/4*3-padding;if(!decoded||decoded>768||decoded%2)return Kind::Invalid;
            for(size_t i=0;i<n-padding;++i){const char c=assistant->data[i];if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='+'||c=='/'))return Kind::Invalid;}
            std::strcpy(assistant->kind,"chunk");return Kind::Assistant;
        }
        return Kind::Invalid;
    }
    if(!std::strcmp(fields[8],"device/query")){
        if(std::strcmp(fields[6],"console")||!query||
           !value(fields[10],"id",query->id,sizeof(query->id))||!identifier(query->id)||
           !value(fields[10],"kind",query->kind,sizeof(query->kind))||!valid_query(query->kind))return Kind::Invalid;
        return Kind::Query;
    }
    if(!std::strcmp(fields[8],"ui/navigation")){
        if(!navigation||!value(fields[10],"id",navigation->id,sizeof(navigation->id))||!identifier(navigation->id)||
           !value(fields[10],"action",navigation->action,sizeof(navigation->action))||!valid_action(navigation->action))return Kind::Invalid;
        return Kind::Navigation;
    }
    if(!std::strcmp(fields[8],"ui/project_state")){
        char connected[4]{};
        if(!project||!value(fields[10],"lanchat",connected,sizeof(connected))||(std::strcmp(connected,"0")&&std::strcmp(connected,"1")))return Kind::Invalid;
        project->lanchat=connected[0]=='1';return Kind::ProjectState;
    }
    if(std::strcmp(fields[8],"ui/message")||!message)return Kind::Invalid;
    *message=Message{};
    if(!value(fields[10],"id",message->id,sizeof(message->id))||!identifier(message->id)||
       !value(fields[10],"sender",message->sender,sizeof(message->sender))||!*message->sender||
       !value(fields[10],"origin",message->origin,sizeof(message->origin))||
       !value(fields[10],"time",message->time,sizeof(message->time))||
       !value(fields[10],"text",message->text,sizeof(message->text))||!*message->text)return Kind::Invalid;
    return Kind::Message;
}
size_t encode_ack(const char* id,const char* status,char* output,size_t capacity,uint32_t now){
    if(!id||std::strlen(id)>63||!identifier(id)||!status||
       (std::strcmp(status,"accepted")&&std::strcmp(status,"rendered")&&std::strcmp(status,"rejected")))return 0;
    char payload[112];std::snprintf(payload,sizeof(payload),"id=%s;status=%s",id,status);
    return wrap(output,capacity,"ui/message_ack",payload,now);
}
size_t encode_capabilities(char* output,size_t capacity,uint32_t now,bool audio,bool dragon,bool claude,bool nagi){
    char payload[192];std::snprintf(payload,sizeof(payload),"version=1;pages=home,inbox,ppm,link,device;language=zh,en;text_max=384;navigation=1;query=1;immersion=1;pcm=%u;dragon=%u;claude=%u;nagi=%u;audio_queue=%u",audio?16000:0,dragon?1:0,claude?1:0,nagi?1:0,audio?1:0);
    return wrap(output,capacity,"ui/capabilities",payload,now);
}
size_t encode_query_reply(const char* payload,char* output,size_t capacity,uint32_t now){return wrap(output,capacity,"device/query_reply",payload,now);}
size_t encode_view(const char* payload,char* output,size_t capacity,uint32_t now){return wrap(output,capacity,"ui/view_state",payload,now);}
size_t encode_audio_status(const char* payload,char* output,size_t capacity,uint32_t now){return wrap(output,capacity,"ui/audio_status",payload,now);}
bool FrameReader::feed(const uint8_t* data,size_t size,Callback callback,void* context){
    for(size_t i=0;i<size;++i){
        if(header_size_<4){header_=(header_<<8)|data[i];++header_size_;if(header_size_==4&&(header_==0||header_>kFrameMax))return false;}
        else{storage_[used_++]=static_cast<char>(data[i]);if(used_==header_){storage_[used_]=0;callback(storage_,used_,context);reset();}}
    }
    return true;
}
}
