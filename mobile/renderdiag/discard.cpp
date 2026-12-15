#include <cassert>
#include <cstdio>
#include <memory>
template<class T> using Rc=std::shared_ptr<T>;
struct DxvkError {};
#define unlikely(v) (v)
struct DxvkResourceAllocation {
    bool valid=true;
    void* mapPtr(){return valid?this:nullptr;}
};
struct Test {
    Rc<DxvkResourceAllocation> m_allocation=std::make_shared<DxvkResourceAllocation>();
    int fault;
    Test* GetMapBuffer(){return this;}
    Rc<DxvkResourceAllocation> allocateStorage(){
        if(fault==1) return nullptr;
        if(fault==2) throw DxvkError();
        if(fault==3) throw std::bad_alloc();
        auto next=std::make_shared<DxvkResourceAllocation>();
        next->valid=fault!=4;
        return next;
    }
#include "discard.inc"
};
int main(){
    Test t{};
    auto previous=t.m_allocation;
    for(t.fault=1;t.fault<=4;t.fault++){
        assert(!t.DiscardMapSlice());
        assert(t.m_allocation==previous && previous->mapPtr());
    }
    auto next=t.DiscardMapSlice();
    assert(next && next==t.m_allocation && previous!=next && previous->mapPtr());
    puts("DXVK transactional rename passed success, null allocation, driver exception, OOM and missing mapping");
}
