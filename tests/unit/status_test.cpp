#include <gtest/gtest.h>

#include <string>

#include "error/status.h"
#include "rhi_c.h"
#include "rhi_status_bridge.h"

namespace {

using rookie::base::ErrorCode;
using rookie::base::Status;

TEST(StatusBridge, CapabilityCodesMatchBaseErrorCode) {
    static_assert(static_cast<int>(RHI_OK) == static_cast<int>(ErrorCode::kOk));
    static_assert(static_cast<int>(RHI_ERR_INVALID_ARGUMENT) ==
                  static_cast<int>(ErrorCode::kInvalidArgument));
    static_assert(static_cast<int>(RHI_ERR_OUT_OF_RANGE) ==
                  static_cast<int>(ErrorCode::kOutOfRange));
    static_assert(static_cast<int>(RHI_ERR_NOT_FOUND) ==
                  static_cast<int>(ErrorCode::kNotFound));
    static_assert(static_cast<int>(RHI_ERR_ALREADY_EXISTS) ==
                  static_cast<int>(ErrorCode::kAlreadyExists));
    static_assert(static_cast<int>(RHI_ERR_IO_ERROR) ==
                  static_cast<int>(ErrorCode::kIoError));
    static_assert(static_cast<int>(RHI_ERR_UNSUPPORTED) ==
                  static_cast<int>(ErrorCode::kNotSupported));
    static_assert(static_cast<int>(RHI_ERR_NOT_IMPLEMENTED) ==
                  static_cast<int>(ErrorCode::kNotImplemented));
    static_assert(static_cast<int>(RHI_ERR_TIMEOUT) ==
                  static_cast<int>(ErrorCode::kTimeout));
    static_assert(static_cast<int>(RHI_ERR_CANCELLED) ==
                  static_cast<int>(ErrorCode::kCancelled));
    static_assert(static_cast<int>(RHI_ERR_INTERNAL) ==
                  static_cast<int>(ErrorCode::kInternal));

    EXPECT_EQ(rookie::rhi::to_rhi_status(Status::success()), RHI_OK);
    EXPECT_EQ(rookie::rhi::to_rhi_status(Status::error(ErrorCode::kInvalidArgument, "bad")),
              RHI_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(rookie::rhi::to_rhi_status(Status::error(ErrorCode::kNotSupported, "no")),
              RHI_ERR_UNSUPPORTED);
    EXPECT_EQ(rookie::rhi::to_rhi_status(Status::error(ErrorCode::kInternal, "boom")),
              RHI_ERR_INTERNAL);
}

TEST(StatusBridge, DomainErrorsRoundTripThroughMessagePrefix) {
    const rhi_status_t domain_codes[] = {
        RHI_ERR_OUT_OF_MEMORY, RHI_ERR_DEVICE_LOST, RHI_ERR_VALIDATION,
        RHI_ERR_STALE_HANDLE,  RHI_ERR_NOT_READY,   RHI_ERR_BACKEND,
    };
    for (rhi_status_t code : domain_codes) {
        const Status status = rookie::rhi::make_status(code, "detail");
        EXPECT_FALSE(status.ok());
        EXPECT_NE(status.message().find("detail"), std::string::npos);
        EXPECT_EQ(rookie::rhi::to_rhi_status(status), code);
    }
}

TEST(LastError, CopiesBoundedMessageAndReturnsCode) {
    rookie::rhi::set_last_error(
        rookie::rhi::make_status(RHI_ERR_OUT_OF_MEMORY, "vulkan: vkAllocateMemory failed"));
    char small[8] = {};
    EXPECT_EQ(rhi_get_last_error(small, sizeof(small)), RHI_ERR_OUT_OF_MEMORY);
    EXPECT_EQ(std::string(small), "out_of_");

    char full[128] = {};
    EXPECT_EQ(rhi_get_last_error(full, sizeof(full)), RHI_ERR_OUT_OF_MEMORY);
    EXPECT_STREQ(full, "out_of_memory: vulkan: vkAllocateMemory failed");

    EXPECT_EQ(rhi_get_last_error(nullptr, 0), RHI_ERR_OUT_OF_MEMORY);
}

TEST(LastError, SuccessHasNoMessage) {
    rookie::rhi::set_last_error(RHI_ERR_INVALID_ARGUMENT, "first");
    rookie::rhi::set_last_error(Status::success());
    char buf[32] = "unchanged";
    EXPECT_EQ(rhi_get_last_error(buf, sizeof(buf)), RHI_OK);
    EXPECT_STREQ(buf, "");
}

}  // namespace
