LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := SkinIdentity
LOCAL_SRC_FILES := jni/main.cpp
LOCAL_LDLIBS := -llog
LOCAL_CFLAGS := -O2 -fvisibility=hidden -DAML32
LOCAL_CPPFLAGS := -std=c++17 -fexceptions -frtti -DAML32
LOCAL_C_INCLUDES := $(LOCAL_PATH)/mod $(LOCAL_PATH)

include $(BUILD_SHARED_LIBRARY)
