#pragma once
// Stand-in for OptiScaler's Config, for building the real dlssnr/DlssNr_Presets.cpp with g++
// (tests/nr_presets_unit.cpp). CustomOptional, Scaler, NrPassOverrides and every field are copied from
// OptiScaler/Config.h; the test fails when one of these lines no longer appears there.
#include <concepts>
#include <cstdint>
#include <optional>
#include <string>

enum HasDefaultValue
{
    WithDefault,
    NoDefault,
    SoftDefault // Change always gets saved to the config
};

template <class T, HasDefaultValue defaultState = WithDefault> class CustomOptional : public std::optional<T>
{
  private:
    T _defaultValue;
    std::optional<T> _configIni;
    bool _volatile;

  public:
    CustomOptional(T defaultValue)
        requires(defaultState != NoDefault)
        : std::optional<T>(), _defaultValue(std::move(defaultValue)), _configIni(std::nullopt), _volatile(false)
    {
    }

    CustomOptional()
        requires(defaultState == NoDefault)
        : std::optional<T>(), _defaultValue(T {}), _configIni(std::nullopt), _volatile(false)
    {
    }

    // Prevents a change from being saved to ini
    constexpr void set_volatile_value(const T& value)
    {
        if (!_volatile)
        { // make sure the previously set value is saved
            if (this->has_value())
                _configIni = this->value();
            else
                _configIni = std::nullopt;
        }
        _volatile = true;
        std::optional<T>::operator=(value);
    }

    // Use this when first setting a CustomOptional
    constexpr void set_from_config(const std::optional<T>& opt)
    {
        if (!this->has_value())
        {
            _configIni = opt;
            std::optional<T>::operator=(opt);
        }
    }

    constexpr CustomOptional& operator=(const T& value)
    {
        _volatile = false;
        std::optional<T>::operator=(value);
        return *this;
    }

    constexpr CustomOptional& operator=(T&& value)
    {
        _volatile = false;
        std::optional<T>::operator=(std::move(value));
        return *this;
    }

    constexpr CustomOptional& operator=(const std::optional<T>& opt)
    {
        _volatile = false;
        std::optional<T>::operator=(opt);
        return *this;
    }

    constexpr CustomOptional& operator=(std::optional<T>&& opt)
    {
        _volatile = false;
        std::optional<T>::operator=(std::move(opt));
        return *this;
    }

    // Needed for string literals for some reason
    constexpr CustomOptional& operator=(const char* value)
        requires std::same_as<T, std::string>
    {
        _volatile = false;
        std::optional<T>::operator=(T(value));
        return *this;
    }

    constexpr T value_or_default() const&
        requires(defaultState != NoDefault)
    {
        return this->has_value() ? this->value() : _defaultValue;
    }

    constexpr T value_or_default() &&
        requires(defaultState != NoDefault)
    {
        return this->has_value() ? std::move(this->value()) : std::move(_defaultValue);
    }

    constexpr std::optional<T> value_for_config()
        requires(defaultState == WithDefault)
    {
        if (_volatile)
        {
            if (_configIni != _defaultValue)
                return _configIni;

            return std::nullopt;
        }

        if (!this->has_value() || *this == _defaultValue)
            return std::nullopt;

        return this->value();
    }

    constexpr std::optional<T> value_for_config()
        requires(defaultState != WithDefault)
    {
        if (_volatile)
            return _configIni;

        if (this->has_value())
            return this->value();

        return std::nullopt;
    }

    constexpr T value_for_config_or(T other)
    {
        auto option = value_for_config();

        if (option.has_value())
            return option.value();
        else
            return other;
    }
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

class Config
{
  public:
    CustomOptional<float> DlssNrAutoExposureHighlightProtection { 0.0f };
    CustomOptional<float> DlssNrAutoExposureTrim { 5.0f };
    CustomOptional<std::string> DlssNrAutoExposureTrimAnchors { "" };
    CustomOptional<bool> DlssNrAutoMask { true };
    CustomOptional<float> DlssNrColourStrength { 1.0f };
    CustomOptional<bool> DlssNrDeferredDlss { false };
    CustomOptional<bool> DlssNrDenoiseFirst { false };
    CustomOptional<int> DlssNrDenoiseFirstEdit { 1 };
    CustomOptional<bool> DlssNrDenoiseFirstFireflyGuard { true };
    CustomOptional<bool> DlssNrDenoiseFirstFlipJitter { false };
    CustomOptional<int> DlssNrDenoiseFirstKernel { 1 };
    CustomOptional<bool> DlssNrDenoiseFirstNeighbourhoodClamp { false };
    CustomOptional<bool> DlssNrDenoiseFirstShift { true };
    CustomOptional<int> DlssNrDenoiseFirstStep { 2 };
    CustomOptional<float> DlssNrEnvironmentColour { 1.0f };
    CustomOptional<float> DlssNrEnvironmentDetail { 1.0f };
    CustomOptional<std::string> DlssNrExposureTrimAnchors { "" };
    CustomOptional<bool> DlssNrFinishedPicture { false };
    CustomOptional<float> DlssNrHaloBrightSuppression { 0.0f };
    CustomOptional<float> DlssNrHaloRadius { 2.0f };
    CustomOptional<float> DlssNrHaloSuppression { 0.0f };
    CustomOptional<bool> DlssNrHdrTransfer { false };
    CustomOptional<bool> DlssNrHistoryRejection { false };
    CustomOptional<float> DlssNrIntensity { 1.0f };
    CustomOptional<float> DlssNrLocalStructure { 1.0f };
    CustomOptional<float> DlssNrLocalTone { 1.0f };
    CustomOptional<bool> DlssNrMatchGuides { true };
    CustomOptional<float> DlssNrMaxRatio { 2.0f };
    CustomOptional<uint32_t> DlssNrPasses { 1 };
    CustomOptional<uint32_t> DlssNrPreset { 0 };
    CustomOptional<int> DlssNrPrivateUpscaler { 0 };
    CustomOptional<float> DlssNrReapplyGain { 0.81f };
    CustomOptional<bool> DlssNrRenderMotionScale { true };
    CustomOptional<float> DlssNrReplaceDetailStrength { 0.0f };
    CustomOptional<bool> DlssNrResidualAcrossRr { false };
    CustomOptional<float> DlssNrResidualAcrossRrBlend { 0.08f };
    CustomOptional<float> DlssNrResidualConfidenceSensitivity { 0.0f };
    CustomOptional<uint32_t> DlssNrReversibleMode { 0 };
    CustomOptional<bool> DlssNrRunBeforeSr { true };
    CustomOptional<Scaler> DlssNrScalingDownscaler { Scaler::Lanczos3 };
    CustomOptional<float> DlssNrSkinColour { 1.0f };
    CustomOptional<float> DlssNrSkinDetail { 1.0f };
    CustomOptional<bool> DlssNrSkinProtection { false };
    CustomOptional<float> DlssNrSkinStructure { -1.0f };
    CustomOptional<float> DlssNrSpatialCenterX { 80.0f };
    CustomOptional<float> DlssNrSpatialCenterY { 80.0f };
    CustomOptional<bool> DlssNrSpatialCompression { false };
    CustomOptional<float> DlssNrSpatialOffsetX { 0.0f };
    CustomOptional<float> DlssNrSpatialOffsetY { 0.0f };
    CustomOptional<float> DlssNrSpatialShiftX { 0.0f };
    CustomOptional<float> DlssNrSpatialShiftY { 0.0f };
    CustomOptional<float> DlssNrSpatialWorkX { 90.0f };
    CustomOptional<float> DlssNrSpatialWorkY { 90.0f };
    CustomOptional<uint32_t> DlssNrStyle { 0 };
    CustomOptional<uint32_t> DlssNrTransfer { 1 };
    CustomOptional<float> DlssNrTransferStrength { 1.0f };
    CustomOptional<bool> DlssNrUnlockPasses { false };
    CustomOptional<float> DlssNrWhitePointScale { 1.0f };
    CustomOptional<uint32_t> DlssNrWhitePointSource { 0u };
    CustomOptional<float> DlssNrWhitePointTrim { 1.0f };
    CustomOptional<float> DlssNrWorkingScale { 1.0f };
    struct NrPassOverrides
    {
        CustomOptional<uint32_t, NoDefault> preset, style;
        CustomOptional<float, NoDefault> intensity, structure, tone, skin;
        CustomOptional<bool, NoDefault> autoMask;
        // Skip the model on this pass and repeat the last model pass's change (upstream wilsjo2 4016cd4b).
        CustomOptional<bool, NoDefault> reapply;
        // Run the model but take its transformer, or every block at 1/borrowLevel size and below, from the frame's
        // first evaluation (upstream wilsjo2 4016cd4b; NrPassBorrow). Re-apply wins over both.
        CustomOptional<bool, NoDefault> borrowTransformer, borrowBelow;
        CustomOptional<uint32_t, NoDefault> borrowLevel;
        // Optional resolution/reconstruction profile, independent of model tuning (upstream wilsjo2 b16dc70b).
        // Any value on an active later pass runs every pass at its own size (DlssNr::Profiles).
        CustomOptional<float, NoDefault> workingScale;
        CustomOptional<Scaler, NoDefault> scalingDownscaler;
        CustomOptional<uint32_t, NoDefault> transfer;
        CustomOptional<int, NoDefault> privateUpscaler;
        CustomOptional<bool, NoDefault> spatialCompression;
        CustomOptional<float, NoDefault> spatialCenterX, spatialCenterY, spatialWorkX, spatialWorkY;
        CustomOptional<float, NoDefault> spatialOffsetX, spatialOffsetY, spatialShiftX, spatialShiftY;
    };
    NrPassOverrides DlssNrPassOverrides[29]; // Existing Pass2..Pass30 INI keys remain unchanged.
};
