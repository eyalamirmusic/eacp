#pragma once

#import <AVFoundation/AVFoundation.h>

namespace eacp::Cameras
{
NSArray<AVCaptureDeviceType>* platformDiscoveryDeviceTypes();
} // namespace eacp::Cameras
