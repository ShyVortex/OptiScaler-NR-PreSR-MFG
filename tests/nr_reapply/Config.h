#pragma once
// Minimal stand-in for OptiScaler's Config, enough for dlssnr/PassProfiles.h
// (tests/nr_reapply_unit.cpp, tests/nr_pass_profiles_unit.cpp).
#include <cstdint>
#include <iterator>
#include <optional>

struct NoDefault
{
};

enum class Scaler : uint32_t
{
    FSR1 = 0,
    Bicubic = 1,
    CatmullRom = 2,
    Lanczos2 = 3,
    Lanczos3 = 4,
    Kaiser2 = 5,
    Kaiser3 = 6,
    Magic = 7,
    Count
};

template <class T, class D = void> class CustomOptional
{
  public:
    CustomOptional() = default;
    CustomOptional(T fallback) : _fallback(fallback) {}
    CustomOptional& operator=(const T& value)
    {
        _value = value;
        return *this;
    }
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
    CustomOptional<uint32_t> DlssNrPasses { 1 };
    CustomOptional<float> DlssNrWorkingScale { 1.0f };
    CustomOptional<Scaler> DlssNrScalingDownscaler { Scaler::Lanczos3 };
    CustomOptional<uint32_t> DlssNrTransfer { 1 };
    CustomOptional<int> DlssNrPrivateUpscaler { 0 };
    CustomOptional<bool> DlssNrSpatialCompression { false };
    CustomOptional<float> DlssNrSpatialCenterX { 80 }, DlssNrSpatialCenterY { 80 };
    CustomOptional<float> DlssNrSpatialWorkX { 90 }, DlssNrSpatialWorkY { 90 };
    CustomOptional<float> DlssNrSpatialOffsetX { 0 }, DlssNrSpatialOffsetY { 0 };
    CustomOptional<float> DlssNrSpatialShiftX { 0 }, DlssNrSpatialShiftY { 0 };
    struct NrPassOverrides
    {
        CustomOptional<uint32_t, NoDefault> preset, style;
        CustomOptional<float, NoDefault> intensity, structure, tone, skin;
        CustomOptional<bool, NoDefault> autoMask;
        CustomOptional<bool, NoDefault> reapply;
        CustomOptional<bool, NoDefault> borrowTransformer, borrowBelow;
        CustomOptional<uint32_t, NoDefault> borrowLevel;
        CustomOptional<float, NoDefault> workingScale;
        CustomOptional<Scaler, NoDefault> scalingDownscaler;
        CustomOptional<uint32_t, NoDefault> transfer;
        CustomOptional<int, NoDefault> privateUpscaler;
        CustomOptional<bool, NoDefault> spatialCompression;
        CustomOptional<float, NoDefault> spatialCenterX, spatialCenterY, spatialWorkX, spatialWorkY;
        CustomOptional<float, NoDefault> spatialOffsetX, spatialOffsetY, spatialShiftX, spatialShiftY;
    };
    NrPassOverrides DlssNrPassOverrides[29];
    CustomOptional<float> DlssNrReapplyGain { 0.81f };
};
