#include "terminal_protocol.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
using terminal::Kind;
static std::string fixture(const std::string& payload){return "1|event|at_least_once|7|1700000000000|30000|console|robomind-s3|ui/message|test|"+payload;}
static Kind decode(std::string text,terminal::Message& message){terminal::ProjectState project;return terminal::decode(text.data(),text.size(),&message,&project);}
static std::vector<uint8_t> framed(const std::string& text){const auto n=static_cast<uint32_t>(text.size());std::vector<uint8_t> result={static_cast<uint8_t>(n>>24),static_cast<uint8_t>(n>>16),static_cast<uint8_t>(n>>8),static_cast<uint8_t>(n)};result.insert(result.end(),text.begin(),text.end());return result;}
int main(){
    const std::string payload="id=42;sender=Nagi;origin=Direct;time=15%3A22;text=%E8%AE%BE%E5%A4%87%7C%E8%BF%9E%E6%8E%A5%3B%E7%8A%B6%E6%80%81%0A%5C";
    terminal::Message message{};
    assert(decode(fixture(payload),message)==Kind::Message);
    assert(std::string(message.text)==u8"设备|连接;状态\n\\");
    assert(std::string(message.id)=="42"&&std::string(message.time)=="15:22");
    assert(decode(fixture(payload+";id=99"),message)==Kind::Invalid);
    assert(decode(fixture("id=42;sender=Nagi;origin=Direct;time=now;text=%00"),message)==Kind::Invalid);
    assert(decode(fixture("id=42;sender=Nagi;origin=Direct;time=now;text=%C0%80"),message)==Kind::Invalid);
    assert(decode(fixture("id=42;sender=Nagi;origin=Direct;time=now;text=%ED%A0%80"),message)==Kind::Invalid);
    assert(decode(fixture("id=42;sender=Nagi;origin=Direct;time=now;text=%E8%AE"),message)==Kind::Invalid);
    assert(decode(fixture("id=42;sender=Nagi;origin=Direct;time=now;text="+std::string(384,'a')),message)==Kind::Message);
    assert(decode(fixture("id=42;sender=Nagi;origin=Direct;time=now;text="+std::string(385,'a')),message)==Kind::Invalid);
    auto wrong=fixture(payload);wrong.replace(wrong.find("30000"),5,"30x");assert(decode(wrong,message)==Kind::Invalid);
    wrong=fixture(payload);wrong.replace(wrong.find("robomind-s3"),11,"other-board");assert(decode(wrong,message)==Kind::Invalid);
    std::array<char,terminal::kFrameMax+1> storage{};terminal::FrameReader reader(storage.data());unsigned frames=0;
    auto callback=[](char* text,size_t n,void* context){terminal::Message m{};terminal::ProjectState p{};assert(terminal::decode(text,n,&m,&p)==Kind::Message);++*static_cast<unsigned*>(context);};
    const auto bytes=framed(fixture(payload));for(auto byte:bytes)assert(reader.feed(&byte,1,callback,&frames));assert(frames==1);
    auto multiple=bytes;multiple.insert(multiple.end(),bytes.begin(),bytes.end());assert(reader.feed(multiple.data(),multiple.size(),callback,&frames));assert(frames==3);
    const uint8_t bad[]={0,0,0,0};assert(!reader.feed(bad,4,callback,&frames));reader.reset();
    const uint8_t huge[]={0,0,16,0};assert(!reader.feed(huge,4,callback,&frames));reader.reset();
    assert(reader.feed(bytes.data(),bytes.size(),callback,&frames));assert(frames==4);
    char ack[512];const size_t n=terminal::encode_ack("42","rendered",ack,sizeof(ack),100);
    const auto* u=reinterpret_cast<const unsigned char*>(ack);const uint32_t length=(uint32_t(u[0])<<24)|(uint32_t(u[1])<<16)|(uint32_t(u[2])<<8)|u[3];
    assert(n==length+4&&std::string(ack+4,length).find("ui/message_ack|terminal|id=42;status=rendered")!=std::string::npos);
    assert(!terminal::encode_ack("bad;id","rendered",ack,sizeof(ack),100));
    terminal::Navigation nav{};terminal::ProjectState project{};
    std::string command="1|event|at_least_once|8|1700000000000|5000|console|robomind-s3|ui/navigation|test|id=nav1;action=device";
    assert(terminal::decode(command.data(),command.size(),&message,&project,&nav)==Kind::Navigation);
    assert(std::string(nav.id)=="nav1"&&std::string(nav.action)=="device");
    command="1|event|at_least_once|8|1700000000000|5000|console|robomind-s3|ui/navigation|test|id=nav1;action=reboot";
    assert(terminal::decode(command.data(),command.size(),&message,&project,&nav)==Kind::Invalid);
    terminal::Query query{};
    command="1|event|at_least_once|9|100|5000|console|robomind-s3|device/query|test|id=q1;kind=perception";
    assert(terminal::decode(command.data(),command.size(),&message,&project,&nav,&query)==Kind::Query);
    assert(std::string(query.id)=="q1"&&std::string(query.kind)=="perception");
    command="1|event|at_least_once|9|100|5000|console|robomind-s3|device/query|test|id=q1;kind=reboot";
    assert(terminal::decode(command.data(),command.size(),&message,&project,&nav,&query)==Kind::Invalid);
    command="1|event|at_least_once|9|100|5000|console|robomind-s3|device/query|test|id=q1;kind=link;id=q2";
    assert(terminal::decode(command.data(),command.size(),&message,&project,&nav,&query)==Kind::Invalid);
    command="1|event|at_least_once|9|100|5000|other|robomind-s3|device/query|test|id=q1;kind=device";
    assert(terminal::decode(command.data(),command.size(),&message,&project,&nav,&query)==Kind::Invalid);
    const size_t response=terminal::encode_query_reply("id=q1;kind=device;version=1;up=100;heap=10000",ack,sizeof(ack),100);
    assert(response>4&&std::string(ack+4,response-4).find("device/query_reply|terminal|id=q1")!=std::string::npos);
    assert(!terminal::encode_query_reply("id=q1",ack,8,100));
    std::puts("PASS terminal protocol: UTF-8, escaping, bounds, malformed frames, fragmentation, coalescing, ACK framing");
}
