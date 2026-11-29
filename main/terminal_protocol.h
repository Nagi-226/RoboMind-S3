#pragma once
#include <cstddef>
#include <cstdint>

namespace terminal {
constexpr size_t kFrameMax=2048;
constexpr size_t kTextMax=384;
constexpr size_t kInboxMax=8;
struct Message {
    char id[64]{};
    char sender[64]{};
    char origin[32]{};
    char time[16]{};
    char text[kTextMax+1]{};
    uint32_t received_ms=0;
    bool read=false;
    bool rendered=false;
};
struct ProjectState { bool lanchat=false; };
struct Navigation { char id[64]{}; char action[20]{}; };
struct Query { char id[64]{}; char kind[16]{}; };
struct Assistant {
    char id[64]{},kind[16]{},text[385]{},data[1025]{};
    uint32_t sequence=0,bytes=0,segment=0;
};
enum class Kind { Invalid, Message, ProjectState, Navigation, Query, Assistant };
// Caller supplies a mutable, NUL-terminated frame; no dynamic allocation.
Kind decode(char* frame, size_t size, Message* message, ProjectState* project, Navigation* navigation=nullptr, Query* query=nullptr, Assistant* assistant=nullptr);
bool valid_query(const char* kind);
size_t encode_query_reply(const char* payload,char* output,size_t capacity,uint32_t now);
bool valid_action(const char* action);
bool valid_utf8(const char* text);
size_t encode_ack(const char* id,const char* status,char* output,size_t capacity,uint32_t now);
size_t encode_capabilities(char* output,size_t capacity,uint32_t now,bool audio=true,bool dragon=false,bool claude=false,bool nagi=false);
size_t encode_view(const char* payload,char* output,size_t capacity,uint32_t now);
size_t encode_audio_status(const char* payload,char* output,size_t capacity,uint32_t now);

class FrameReader {
public:
    using Callback=void (*)(char*,size_t,void*);
    explicit FrameReader(char* storage):storage_(storage){}
    // False means invalid length: caller must disconnect, never attempt resync in payload.
    bool feed(const uint8_t* data,size_t size,Callback callback,void* context);
    void reset(){header_=0;header_size_=0;used_=0;}
private:
    char* storage_;
    uint32_t header_=0;
    unsigned header_size_=0;
    size_t used_=0;
};
}
