// SPDX-License-Identifier: Apache-2.0
// Copyright 2021 Chair of EDA, Technical University of Munich

////////////////////////////////////////////////////////////////////////////////////////////////////
/// @file mif2tlm_bridge.h
/// @date 2021-10-27
/// @brief memory interface to tlm (mif2tlm) bridge inspired by axi2tlm bridges
/// (at: https://github.com/Xilinx/libsystemctlm-soc.git)
////////////////////////////////////////////////////////////////////////////////////////////////////

#ifndef __CV32E40P_VP_MIF2TLM_BRIDGE_H__
#define __CV32E40P_VP_MIF2TLM_BRIDGE_H__

#ifndef SC_INCLUDE_DYNAMIC_PROCESSES
#define SC_INCLUDE_DYNAMIC_PROCESSES
#endif
#include <systemc>
#include "tlm_utils/simple_initiator_socket.h"

#include "util/logging.hpp"

template <int ADDR_WIDTH, int DATA_WIDTH, int BYTE_EN_WIDTH>
class mif_signals : public sc_core::sc_module
{
  public:
    // addr, request, grant = commons
    sc_signal<bool, SC_MANY_WRITERS> req{ "req" };
    sc_signal<sc_bv<ADDR_WIDTH>, SC_MANY_WRITERS> addr{ "addr" };
    sc_signal<bool, SC_MANY_WRITERS> gnt{ "gnt" };
    // read channel
    sc_signal<bool, SC_MANY_WRITERS> rvalid{ "rvalid" };
    sc_signal<sc_bv<DATA_WIDTH>, SC_MANY_WRITERS> rdata{ "rdata" };
    // write channel
    sc_signal<bool, SC_MANY_WRITERS> we{ "we" };
    sc_signal<sc_bv<BYTE_EN_WIDTH>, SC_MANY_WRITERS> be{ "be" };
    sc_signal<sc_bv<DATA_WIDTH>, SC_MANY_WRITERS> wdata{ "wdata" };

    template <typename T>
    void connect(T &dev, const char *prefix)
    {
        signal_connect(&dev, prefix, req);
        signal_connect(&dev, prefix, addr);
        signal_connect(&dev, prefix, gnt);

        signal_connect(&dev, prefix, rvalid);
        signal_connect(&dev, prefix, rdata);

        signal_connect_optional(&dev, prefix, we);
        signal_connect_optional(&dev, prefix, be);
        signal_connect_optional(&dev, prefix, wdata);
    }

    template <typename T>
    void connect(T *dev)
    {
        /* Write address channel.  */
        dev->req(req);
        dev->addr(addr);
        dev->gnt(gnt);

        dev->rvalid(rvalid);
        dev->rdata(rdata);

        dev->we(we);
        dev->be(be);
        dev->wdata(wdata);
    }

    template <typename T>
    void connect(T &dev)
    {
        connect(&dev);
    }

    mif_signals(sc_core::sc_module_name name) {}
};

class mif_common
{
  public:
    template <typename T>
    mif_common(T *mod)
        : clk(mod->clk)
        , resetn(mod->resetn)
    {
    }

    mif_common(sc_in<bool> &_clk, sc_in<bool> &_resetn)
        : clk(_clk)
        , resetn(_resetn)
    {
    }

    void wait_for_reset_release()
    {
        do
        {
            sc_core::wait(clk.posedge_event());
        } while (resetn.read() == false);
    }

    bool reset_asserted() { return resetn.read() == false; }

    void wait_abort_on_reset(sc_in<bool> &sig)
    {
        do
        {
            sc_core::wait(clk.posedge_event() | resetn.negedge_event());
        } while (sig.read() == false && resetn.read() == true);
    }

    template <typename T>
    void tlm2mif_clear_fifo(sc_fifo<T *> &fifo)
    {
        while (fifo.num_available() > 0)
        {
            T *tr = fifo.read();

            abort(tr);
        }
    }

    template <typename T>
    void mif2tlm_clear_fifo(sc_fifo<T *> &fifo)
    {
        while (fifo.num_available() > 0)
        {
            T *tr = fifo.read();
            delete tr;
        }
    }

    template <typename T>
    void abort(T *tr)
    {
        tlm::tlm_generic_payload &trans = tr->GetGP();

        trans.set_response_status(tlm::TLM_GENERIC_ERROR_RESPONSE);
        tr->DoneEvent().notify();
    }

  private:
    sc_in<bool> &clk;
    sc_in<bool> &resetn;
};

template <int ADDR_WIDTH, int DATA_WIDTH, int BYTE_EN_WIDTH, bool BYTE_EN = false, bool READ_ONLY = false>
class mif2tlm_bridge : public sc_core::sc_module, public mif_common
{
  public:
    SC_HAS_PROCESS(mif2tlm_bridge);

    sc_in<bool> clk{ "clk" };
    sc_in<bool> resetn{ "resetn" };
    tlm_utils::simple_initiator_socket<mif2tlm_bridge> socket_;

    sc_in<bool> req{ "req" };
    sc_in<sc_bv<ADDR_WIDTH>> addr{ "addr" };
    sc_in<bool> we{ "we" };
    sc_in<sc_bv<BYTE_EN_WIDTH>> be{ "be" };
    sc_in<sc_bv<DATA_WIDTH>> wdata{ "wdata" };

    sc_out<sc_bv<DATA_WIDTH>> rdata{ "rdata" };
    sc_out<bool> rvalid{ "rvalid" };
    sc_out<bool> gnt{ "gnt" };

    static const uint32_t DATA_BUS_BYTES = DATA_WIDTH / 8;
    uint64_t num_transactions_;

    mif2tlm_bridge(sc_core::sc_module_name name)
        : sc_module(name)
        , mif_common(this)
        , num_transactions_(0)
    {
        SC_THREAD(update_process);
        SC_THREAD(reset);

        SC_METHOD(scan_req_lines);
        sensitive << req;
    }

    void scan_req_lines(void) { gnt.write(req.read()); }

    ~mif2tlm_bridge(void) = default;

  private:
    class Transaction
    {
        tlm::tlm_generic_payload *gp_;
        uint64_t alignedAddress_;
        uint32_t dataIdx_;
        uint32_t transaction_id_;
        sc_time delay_;
        bool tlm_ongoing_;

      public:
        uint64_t align(uint64_t addr, uint64_t alignTo) { return ((addr / alignTo) * alignTo); }

        Transaction(tlm::tlm_command cmd, uint64_t address, uint8_t numberBytes, uint32_t transaction_id,
                    uint64_t be_flags, tlm::tlm_generic_payload *gp_ptr = nullptr)
            : gp_(gp_ptr != nullptr ? gp_ptr : new tlm::tlm_generic_payload())
            , alignedAddress_(address)
            , dataIdx_(0)
            , transaction_id_(transaction_id)
            , tlm_ongoing_(false)
            , delay_(SC_ZERO_TIME)
        {

            uint32_t dataLen = get_data_len(address, alignedAddress_, numberBytes);
            uint8_t *data;

            assert(numberBytes > 0);
            assert(dataLen > 0);
            data = new uint8_t[dataLen];

            gp_->set_command(cmd);
            // align the address to 4-byte word - offsets are resolved through byte enable in ri5cy lsu
            address &= ~((uint64_t)(0x3));
            gp_->set_address(address);
            gp_->set_data_length(dataLen);
            gp_->set_data_ptr(reinterpret_cast<unsigned char *>(data));

            sc_bv<BYTE_EN_WIDTH> all_en = -1;
            if (!BYTE_EN || be_flags == all_en.to_uint())
            {
                gp_->set_byte_enable_ptr(NULL);
                gp_->set_byte_enable_length(0);
            }
            else
            {
                // std::cout << "be_flags: " << be_flags << " == " << all_en.to_uint() <<  std::endl;
                uint8_t *be = new uint8_t[dataLen];
                for (int byte_i = 0; byte_i < dataLen; ++byte_i)
                {
                    be[byte_i] = ((be_flags >> byte_i) & 0x1) ? TLM_BYTE_ENABLED : TLM_BYTE_DISABLED;
                    // std::cout << "be[" << byte_i << "]:" << (int)(be[byte_i]);
                }
                gp_->set_byte_enable_ptr(reinterpret_cast<unsigned char *>(be));
                // std::cout << "@" << (long)(gp_->get_byte_enable_ptr());
                gp_->set_byte_enable_length(dataLen);
            }
            gp_->set_streaming_width(dataLen); // required otherwise SCC target throws generic error
            gp_->set_dmi_allowed(false);
            gp_->set_response_status(tlm::TLM_INCOMPLETE_RESPONSE);
        }

        ~Transaction(void) = default;
        //        {
        //            delete[] gp_->get_data_ptr();
        //            if (gp_->get_byte_enable_ptr())
        //            {
        //                delete[] gp_->get_byte_enable_ptr();
        //            }
        //            delete gp_;
        //        }

        uint32_t get_data_len(uint64_t address, uint64_t alignedAddress, uint8_t numberBytes)
        {
            return (numberBytes - (address - alignedAddress));
        }
        unsigned int GetDataLen(void) { return (gp_->get_data_length()); }
        tlm::tlm_command GetCommand(void) { return gp_->get_command(); }
        uint64_t GetAddress(void) { return gp_->get_address(); }
        uint32_t GetTransactionID(void) { return (transaction_id_); }
        tlm::tlm_response_status GetTLMResponse(void) { return (gp_->get_response_status()); }
        void ForceSetTLMResponse(tlm::tlm_response_status x) { gp_->set_response_status(x); }
        void SetTLMOngoing(bool tlm_ongoing = true) { tlm_ongoing_ = tlm_ongoing; }
        bool TLMOngoing(void) { return (tlm_ongoing_); }

        template <typename T1>
        void FillData(T1 &wdata)
        {
            unsigned char *gp_data = gp_->get_data_ptr();

            for (int byte_i = 0; byte_i < gp_->get_data_length(); ++byte_i)
            {
                int firstbit = byte_i * 8;
                int lastbit = firstbit + 8 - 1;
                gp_data[byte_i] = wdata.read().range(lastbit, firstbit).to_uint();
            }
        }

        template <typename T>
        void GetData(T &data)
        {
            unsigned char *gp_data = gp_->get_data_ptr();
            // Set data
            for (int byte_i = 0; byte_i < gp_->get_data_length(); ++byte_i)
            {
                int firstbit = byte_i * 8;
                int lastbit = firstbit + 8 - 1;
                data.range(lastbit, firstbit) = gp_data[byte_i];
            }
        }

        tlm::tlm_generic_payload *GetTLMGenericPayload(void) { return (gp_); }

    }; /* class Transaction */

    sc_fifo<Transaction *> fifo_;

    std::list<Transaction *> req_list_;

    Transaction *GetFirstWithID(std::list<Transaction *> *list, uint32_t transaction_id)
    {
        for (typename std::list<Transaction *>::iterator it = list->begin(); it != list->end(); it++)
        {
            Transaction *t = (*it);

            if (t && t->GetTransactionID() == transaction_id)
            {
                return t;
            }
        }
        return NULL;
    }

    bool InList(std::list<Transaction *> &l, uint32_t transaction_id)
    {
        for (typename std::list<Transaction *>::iterator it = l.begin(); it != l.end(); it++)
        {
            if ((*it)->GetTransactionID() == transaction_id)
            {
                return true;
            }
        }
        return false;
    }
    bool PreviousHaveData(std::list<Transaction *> &l, uint32_t id) { return (true); }
    bool OverlappingAddress(std::list<Transaction *> *list, Transaction *tr)
    {
        for (typename std::list<Transaction *>::iterator it = list->begin(); *it != tr; it++)
        {
            uint64_t address1 = (*it)->GetTLMGenericPayload()->get_address();
            uint64_t address2 = tr->GetTLMGenericPayload()->get_address();

            if ((address1 >> 12) == (address2 >> 12))
            {
                return true;
            }
        }
        return false;
    }
    bool WaitForTransactions(std::list<Transaction *> *list, Transaction *tr) { return OverlappingAddress(list, tr); }

  private:
    /* Threads */

    void update_process(void)
    {
        sc_bv<DATA_WIDTH> rdata_ = rdata;
        tlm::tlm_generic_payload gp{};
        while (true)
        {

            wait(clk.posedge_event());

            auto _req = req.read();
            // rvalid.write(req);
            rvalid.write(0); // default to 0
            if (_req)
            {
                auto _we = we.read();

                Transaction t(_we ? tlm::TLM_WRITE_COMMAND : tlm::TLM_READ_COMMAND, addr.read().to_uint64(),
                              DATA_BUS_BYTES, num_transactions_++, be.read().to_uint(), &gp);

                if (_we)
                {
                    t.FillData(wdata);
                }

                sc_time delay(SC_ZERO_TIME);
                tlm::tlm_generic_payload *gp = t.GetTLMGenericPayload();
                t.SetTLMOngoing();
                socket_->b_transport(*gp, delay);
                wait(delay, resetn.negedge_event());
                t.SetTLMOngoing(false);

                // TODO: consume TLM return type, for legal addresses etc.
                if (!_we)
                {
                    // wait(clk.negedge_event());
                    if (__UNLIKELY(t.GetTLMResponse() != tlm::TLM_OK_RESPONSE))
                    {
                        // set to 0 for reproducable system response
                        // rdata_ = 0; ///< it seems like cv32e40p just reuses the old rdata in cases where valid is set
                        // high. Total mess... keep old value? Not really specified what should happen if target address
                        // does not exist t.ForceSetTLMResponse(tlm::TLM_OK_RESPONSE);
                        fivp::util::logging::LOG_INFO(fivp::util::concat(
                            "INVALID MEM TRANSACTION addr[", TO_HEXSTR_0x032(addr.read().to_uint64()), "] at ",
                            std::to_string(sc_core::sc_time_stamp().to_seconds() * 1e12), " ps."));
                        rvalid.write(0);
                        // Setting rvalid to 0 will block the I/O of RI5CY. If we want to switch back and do this via
                        // NOPIFY we are stuck.
                    }
                    else
                    {
                        t.GetData(rdata_);
                        rvalid.write(1);
                    }
                    rdata.write(rdata_);
                }
                else
                {
                    rvalid.write(1);
                }
            }
        }
    }

    void TLMListClear(std::list<Transaction *> &l)
    {
        // Schedule abort on transactions that are ongoing and abort
        // all others
        for (typename std::list<Transaction *>::iterator it = l.begin(); it != l.end();)
        {
            Transaction *t = (*it);
            it = l.erase(it);
            delete t;
        }
    }

    void reset(void)
    {
        while (true)
        {
            wait(resetn.negedge_event());

            mif2tlm_clear_fifo(fifo_);

            TLMListClear(req_list_);

            num_transactions_ = 0;
        }
    }
};

#endif /* __CV32E40P_VP_MIF2TLM_BRIDGE_H__ */
