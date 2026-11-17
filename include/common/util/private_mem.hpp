#ifndef __PRIVATE_MEM_H__
#define __PRIVATE_MEM_H__
#include "etiss-sc/tlm/generic/mem.h"
#include "systemc"
class privateMem : public etiss_sc::Mem
{
  public:
    privateMem(sc_core::sc_module_name name, etiss_sc::MemParams &&params)
        : etiss_sc::Mem(name, std::move(params))
    {
    }
    std::vector<uint8_t> const &getMem() const { return mem_; }
    void setMem(const std::vector<uint8_t> &m_) const { mem_ = m_; }
};

#endif
