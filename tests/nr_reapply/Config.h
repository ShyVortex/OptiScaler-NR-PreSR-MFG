#pragma once
// Minimal stand-in for OptiScaler's Config, enough for dlssnr/PassProfiles.h (tests/nr_reapply_unit.cpp).
#include <cstdint>
#include <iterator>
#include <optional>

struct NoDefault
{
};

template <class T, class D = void> class CustomOptional
{
  public:
    CustomOptional() = default;
    CustomOptional(T fallback) : _fallback(fallback) {}
    void set(T value) { _value = value; }
    void reset() { _value.reset(); }
    bool has_value() const { return _value.has_value(); }
    T value_or(T fallback) const { return _value.value_or(fallback); }
    T value_or_default() const { return _value.value_or(_fallback); }

  private:
    std::optional<T> _value;
    T _fallback {};
};

class Config
{
  public:
    CustomOptional<uint32_t> DlssNrPreset { 0 }, DlssNrStyle { 0 };
    CustomOptional<float> DlssNrIntensity { 1.0f }, DlssNrLocalStructure { 1.0f }, DlssNrLocalTone { 1.0f };
    CustomOptional<float> DlssNrSkinStructure { -1.0f };
    CustomOptional<bool> DlssNrAutoMask { true };
    struct NrPassOverrides
    {
        CustomOptional<uint32_t, NoDefault> preset, style;
        CustomOptional<float, NoDefault> intensity, structure, tone, skin;
        CustomOptional<bool, NoDefault> autoMask;
        CustomOptional<bool, NoDefault> reapply;
    };
    NrPassOverrides DlssNrPassOverrides[29];
    CustomOptional<float> DlssNrReapplyGain { 0.81f };
};
