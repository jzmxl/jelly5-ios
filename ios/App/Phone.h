/* Jelly5 for iPhone. SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#import <QuartzCore/CAMetalLayer.h>
CAMetalLayer *phone_ui_layer(void);
namespace dev { void wait_idle(); }   /* returns once no frame is being made */
