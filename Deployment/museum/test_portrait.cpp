#include "../../Source/MetaHumanLocalLLM/Private/NeuralPortrait.h"
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

using Bytes = std::vector<uint8_t>;
using Portrait = CompanionPortrait::Renderer;

Bytes readBytes(const std::string& file)
{
    std::ifstream stream(file,std::ios::binary);
    assert(stream);
    return Bytes(std::istreambuf_iterator<char>(stream), {});
}

int main(int argc, char** argv)
{
    assert(argc==2 || argc==3);
    for (std::string name: {"jack","jane","john","sasha"})
    {
        auto base=std::string(argv[1])+"/"+name;
        auto cloud=readBytes(base+".splat");
        auto rig=readBytes(base+".face");
        Portrait r;
        auto valid=[&](){return r.Load(cloud.data(),cloud.size(),rig.data(),rig.size());};
        assert(!r.Load(nullptr,0,nullptr,0));
        assert(!r.Load(cloud.data(),cloud.size()-1,rig.data(),rig.size()));
        assert(!r.Load(cloud.data(),cloud.size(),rig.data(),rig.size()-1));
        rig[0]^=1; assert(!valid()); rig[0]^=1;
        rig[4]^=1; assert(!valid()); rig[4]^=1;
        auto copy=cloud;
        std::fill(cloud.begin(),cloud.begin()+4,255);
        assert(!valid());
        cloud.swap(copy);
        auto start=std::chrono::steady_clock::now();
        assert(valid());
        Bytes idle(Portrait::Width*Portrait::Height*4), moving(idle.size());
        r.Draw(idle.data(),0,0,0);
        auto first=std::chrono::steady_clock::now();
        if (argc==3) std::ofstream(std::string(argv[2])+"/"+name+".bgra",std::ios::binary)
            .write(reinterpret_cast<char*>(idle.data()),idle.size());
        r.Draw(moving.data(),0,1,0);
        assert(idle!=moving);
        r.Draw(moving.data(),0,0,1);
        assert(idle!=moving);
        r.Draw(moving.data(),0,0,0);
        assert(idle==moving);
        for(int i=0;i<27;i++) r.Draw(moving.data(),i/30.f,i/30.f,0);
        using Ms=std::chrono::duration<double,std::milli>;
        std::cout<<name<<" load+draw "<<Ms(first-start).count()<<" ms, frame "
                 <<Ms(std::chrono::steady_clock::now()-first).count()/30<<" ms\n";
    }
}
