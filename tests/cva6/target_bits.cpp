// Regression for vrtlmod target-word shifts, including RV64 bits32..63.
#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <targetdictionary.hpp>

static void require(bool condition, const char *message)
{
    if (!condition)
        throw std::runtime_error(message);
}

template <typename Entry, typename ReadWord>
void check(Entry &entry, unsigned bits, unsigned word_bits, ReadWord read_word)
{
    for (unsigned bit = 0; bit < bits; ++bit)
    {
        entry.reset_mask();
        entry.reset_cntr();
        entry.set_maskBit(bit);
        entry.inj_type_ = vrtlfi::INJ_TYPE::BITFLIP;
        entry.arm();
        entry.inject_synchronous();
        for (unsigned word = 0; word < bits / word_bits; ++word)
            require(read_word(word) == (word == bit / word_bits ? (uint64_t{ 1 } << (bit % word_bits)) : 0),
                    "wrong target bit flipped");
        auto observed = entry.read_data();
        require(observed.size() == bits, "wrong readback width");
        for (unsigned index = 0; index < bits; ++index)
            require(observed[index] == (index == bit), "wrong target readback bit");
        entry.reset_cntr();
        entry.inject_synchronous();
        entry.disarm();
    }
    entry.reset_mask();
    entry.reset_assign_value();
    // Scalar/array assignment masks must retain high bits too.
    entry.set_value_bit(bits - 1);
    entry.reset_value_bit(bits - 1);
}

int main()
{
    try
    {
        IData value32{};
        vrtlfi::td::ZeroD_TDentry<IData> scalar32("scalar32", value32, 32, 32);
        check(scalar32, 32, 32, [&](unsigned) { return value32; });
        QData value64{};
        vrtlfi::td::ZeroD_TDentry<QData> scalar64("scalar64", value64, 64, 64);
        check(scalar64, 64, 64, [&](unsigned) { return value64; });
        scalar64.set_value_bit(63);
        require(scalar64.assign_value_ == (uint64_t{ 1 } << 63), "scalar assignment bit truncated");
        scalar64.reset_value_bit(63);
        require(scalar64.assign_value_ == 0, "scalar assignment reset truncated");
        VlUnpacked<QData, 2> words1{};
        vrtlfi::td::OneD_TDentry<decltype(words1), QData, 2> one("one", words1, 128, 64);
        check(one, 128, 64, [&](unsigned i) { return words1[i]; });
        one.set_value_bit(104);
        require(one.assign_value_[1] == (uint64_t{ 1 } << 40), "array assignment bit truncated");
        one.reset_value_bit(104);
        require(one.assign_value_[1] == 0, "array assignment reset truncated");
        VlUnpacked<VlUnpacked<QData, 2>, 2> words2{};
        vrtlfi::td::TwoD_TDentry<decltype(words2), QData, 2, 2> two("two", words2, 256, 64);
        check(two, 256, 64, [&](unsigned i) { return words2[i / 2][i % 2]; });
        VlUnpacked<VlUnpacked<VlUnpacked<QData, 2>, 2>, 2> words3{};
        vrtlfi::td::ThreeD_TDentry<decltype(words3), QData, 2, 2, 2> three("three", words3, 512, 64);
        check(three, 512, 64, [&](unsigned i) { return words3[i / 4][(i / 2) % 2][i % 2]; });
        std::cout << "992 scalar/array bit positions passed\n";
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
