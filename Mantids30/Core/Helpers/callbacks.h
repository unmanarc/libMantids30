#pragma once

/**
 * @brief Invoke a nonempty callback with the supplied arguments.
 * @param callback Callable to check before invocation.
 * @param ... Arguments passed only when the callback is present.
 */
#define MANTIDS30_CALLBACK(callback, ...) \
    do \
    { \
        if ((callback)) \
        { \
            (callback)(__VA_ARGS__); \
        } \
    } while (false)

/**
 * @brief Return the callback result, or the fallback when the callback is empty.
 * @param callback Callable to check before invocation.
 * @param fallback Value evaluated only when the callback is absent.
 * @param ... Arguments passed only when the callback is present.
 */
#define MANTIDS30_CALLBACK_B(callback, fallback, ...) \
    ((callback) ? (callback)(__VA_ARGS__) : (fallback))
