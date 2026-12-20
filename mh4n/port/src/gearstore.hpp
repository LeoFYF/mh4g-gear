#pragma once
#include <array>
#include <filesystem>
#include <fstream>
#include <string>

namespace gearstore {
using Hash=std::array<unsigned char,32>;
using Record=std::array<unsigned char,86>;
using Outfit=std::array<unsigned,6>;
enum class Result { Miss, Found, Broken };
inline Hash digest(const std::string& b){
    return ::mh4n::cfg::Sha256(reinterpret_cast<const unsigned char*>(b.data()),b.size());
}
template<class T> std::string bytes(const T& value){
    return {reinterpret_cast<const char*>(value.data()),value.size()*sizeof(value[0])};
}
inline std::string hex(const Hash& h){
    const char* d="0123456789abcdef";
    std::string out;
    for(unsigned char v:h){out+=d[v>>4];out+=d[v&15];}
    return out;
}
struct File {
    std::filesystem::path path;
    std::string prefix;
    File(const std::string& who,int slot,const std::string& fingerprint){
        auto id=digest(who);
        path=wardrobe::homePath/"wardrobe-v1"/hex(id)/(std::to_string(slot+1)+".look");
        prefix="G4LOOK01"+bytes(id)+char(slot)+bytes(digest(fingerprint));
    }
    Result read(Outfit& out,Outfit* cells=nullptr,bool slotOnly=false) const {
        out={};
        std::error_code ec;
        if(!std::filesystem::exists(path,ec))return ec?Result::Broken:Result::Miss;
        const size_t end=prefix.size()+(std::filesystem::file_size(path,ec)==129?24:12);
        if(std::filesystem::file_size(path,ec)!=end+32||ec)return Result::Broken;
        std::ifstream f(path,std::ios::binary);
        std::string buf(end+32,0);
        if(!f.read(buf.data(),buf.size())||buf.substr(end)!=bytes(digest(buf.substr(0,end)))||
           buf.compare(0,41,prefix,0,41)!=0)return Result::Broken;
        if(!slotOnly&&buf.compare(0,prefix.size(),prefix)!=0)return Result::Miss;
        for(int i=0;i<6;i++){
            auto j=prefix.size()+2*i;
            out[i]=(unsigned char)buf[j]+256u*(unsigned char)buf[j+1];
        }
        if(cells){
            *cells={};
            if(end==prefix.size()+24)for(int i=0;i<6;i++){
                auto j=prefix.size()+12+2*i;
                (*cells)[i]=(unsigned char)buf[j]+256u*(unsigned char)buf[j+1];
            }
        }
        return Result::Found;
    }
    bool write(const Outfit& value,const Outfit& cells) const {
        namespace fs=std::filesystem;
        std::error_code ec;
        fs::create_directories(path.parent_path(),ec);
        if(ec)return false;
        Outfit old{};
        if(read(old)==Result::Broken)return false;
        std::string payload=prefix;
        for(unsigned v:value){
            if(v>999)return false;
            payload+=char(v&255);payload+=char(v>>8);
        }
        for(auto v:cells){payload+=char(v&255);payload+=char(v>>8);}
        payload+=bytes(digest(payload));
        auto tmp=path;tmp+=".tmp";
        std::ofstream f(tmp,std::ios::binary|std::ios::trunc);
        if(!f.write(payload.data(),payload.size()))return false;
        f.close();
        if(!f)return false;
        File verify=*this;verify.path=tmp;
        if(verify.read(old)!=Result::Found||value!=old)return false;
        fs::rename(tmp,path,ec);
        return !ec;
    }
};
}
