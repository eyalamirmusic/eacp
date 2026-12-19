#import <CoreMotion/CoreMotion.h>

#include "Motion.h"

#include "../ObjC/ObjC.h"
#include "../Utils/Containers.h"

#include <algorithm>

namespace eacp::Motion
{
namespace
{
Maths::Vec3 toVec3(double x, double y, double z)
{
    return {(float) x, (float) y, (float) z};
}

Sample toSample(CMDeviceMotion* motion)
{
    auto* attitude = motion.attitude;
    auto quaternion = attitude.quaternion;
    auto rate = motion.rotationRate;
    auto gravity = motion.gravity;
    auto user = motion.userAcceleration;

    auto sample = Sample {};
    sample.timestamp = motion.timestamp;
    sample.attitude.roll = attitude.roll;
    sample.attitude.pitch = attitude.pitch;
    sample.attitude.yaw = attitude.yaw;
    sample.attitude.quaternion = {quaternion.x, quaternion.y, quaternion.z, quaternion.w};
    sample.rotationRate = toVec3(rate.x, rate.y, rate.z);
    sample.gravity = toVec3(gravity.x, gravity.y, gravity.z);
    sample.userAcceleration = toVec3(user.x, user.y, user.z);
    return sample;
}

// Main thread only.
class SharedMotionManager
{
public:
    bool isAvailable() { return manager.get().deviceMotionAvailable; }

    bool add(Sensor& sensor)
    {
        if (!isAvailable())
            return false;

        sensors.add(&sensor);
        update();
        return true;
    }

    void remove(Sensor& sensor)
    {
        sensors.removeAllMatches(&sensor);
        update();
    }

private:
    double shortestInterval() const
    {
        auto interval = sensors[0]->getOptions().updateInterval;

        for (auto* sensor: sensors)
            interval = std::min(interval, sensor->getOptions().updateInterval);

        return interval;
    }

    void update()
    {
        auto* motion = manager.get();

        if (sensors.empty())
        {
            [motion stopDeviceMotionUpdates];
            return;
        }

        motion.deviceMotionUpdateInterval = shortestInterval();

        if (motion.deviceMotionActive)
            return;

        [motion
            startDeviceMotionUpdatesUsingReferenceFrame:
                CMAttitudeReferenceFrameXArbitraryZVertical
                                                toQueue:[NSOperationQueue mainQueue]
                                            withHandler:^(CMDeviceMotion* data,
                                                          NSError*) {
                                              if (data != nil)
                                                  deliverToAll(toSample(data));
                                            }];
    }

    // Reentrant: a callback may stop or destroy any sensor, itself included.
    void deliverToAll(const Sample& sample)
    {
        auto receivers = sensors;

        for (auto* sensor: receivers)
            if (sensors.contains(sensor))
                Detail::deliver(*sensor, sample);
    }

    ObjC::Ptr<CMMotionManager> manager {[[CMMotionManager alloc] init]};
    Vector<Sensor*> sensors;
};

// Never destroyed, so a static Sensor can still stop at exit.
SharedMotionManager& sharedManager()
{
    static auto* shared = new SharedMotionManager;
    return *shared;
}
} // namespace

bool isAvailable()
{
    return sharedManager().isAvailable();
}

bool Detail::startSensor(Sensor& sensor)
{
    return sharedManager().add(sensor);
}

void Detail::stopSensor(Sensor& sensor)
{
    sharedManager().remove(sensor);
}
} // namespace eacp::Motion
