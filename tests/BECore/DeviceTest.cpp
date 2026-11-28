#include <BECore/Device/Device.h>
#include <BECore/RefCounted/New.h>
#include <gtest/gtest.h>
#include <limits>

namespace BECore::Tests {

    namespace {

        struct Vibration {
            float seconds = 0.0f;
            float strength = 0.0f;
        };

        class FakeDeviceBackend : public IDeviceBackend {
        public:
            bool vibrates = true;
            Vector<Vibration> vibrations;
            Vector<bool> screen;

            bool CanVibrate() override {
                return vibrates;
            }
            bool Vibrate(float seconds, float strength) override {
                if (!vibrates) {
                    return false;
                }
                vibrations.push_back(Vibration{seconds, strength});
                return true;
            }
            void SetKeepScreenOn(bool keepOn) override {
                screen.push_back(keepOn);
            }
        };

    }  // namespace

    TEST(DeviceTest, WithoutABackendNothingVibrates) {
        Device device;
        EXPECT_FALSE(device.CanVibrate());
        EXPECT_FALSE(device.Vibrate(0.1f));
        device.SetKeepScreenOn(false);
        EXPECT_FALSE(device.IsKeepScreenOn());
    }

    TEST(DeviceTest, AVibrationIsCutToItsRangesAndNothingIsNoCall) {
        Device device;
        auto backend = New<FakeDeviceBackend>();
        device.SetBackend(backend);
        EXPECT_TRUE(device.Vibrate(60.0f, 3.0f));
        EXPECT_FALSE(device.Vibrate(0.0f));
        EXPECT_FALSE(device.Vibrate(0.2f, 0.0f));
        EXPECT_FALSE(device.Vibrate(std::numeric_limits<float>::quiet_NaN()));
        EXPECT_FALSE(device.Vibrate(0.2f, std::numeric_limits<float>::quiet_NaN()));
        ASSERT_EQ(backend->vibrations.size(), 1u);
        EXPECT_EQ(backend->vibrations[0].seconds, Device::kMaxVibrateSeconds) << "a wrong number cannot leave the motor running";
        EXPECT_EQ(backend->vibrations[0].strength, 1.0f);
    }

    TEST(DeviceTest, ANewBackendGetsTheScreenSetting) {
        Device device;
        device.SetKeepScreenOn(false);
        auto backend = New<FakeDeviceBackend>();
        device.SetBackend(backend);
        device.SetKeepScreenOn(true);
        EXPECT_EQ(backend->screen, (Vector<bool>{false, true}));
    }

    TEST(DeviceTest, ADeviceWithNothingToVibrateSaysSo) {
        Device device;
        auto backend = New<FakeDeviceBackend>();
        backend->vibrates = false;
        device.SetBackend(backend);
        EXPECT_FALSE(device.CanVibrate());
        EXPECT_FALSE(device.Vibrate(0.1f));
    }

}  // namespace BECore::Tests
