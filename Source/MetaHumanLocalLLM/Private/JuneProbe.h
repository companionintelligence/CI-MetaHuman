#pragma once
// The private Shipping harness emits only fixed-format renderer counters.
// Keep UE logging and the live text/HTTP endpoint disabled in Shipping.
#ifndef JUNE_MUSEUM_SHIPPING_QA
#define JUNE_MUSEUM_SHIPPING_QA 0
#endif
#if JUNE_MUSEUM_SHIPPING_QA
#include <cstdio>
#define JUNE_PROBE(Verbosity, ...) do { \
    const FString JuneSample = FString::Printf(__VA_ARGS__); \
    std::fprintf(stderr, "JuneShipping %.6f %s\n", FDateTime::UtcNow().ToUnixTimestampDecimal(), TCHAR_TO_UTF8(*JuneSample)); \
} while (false)
#else
#define JUNE_PROBE(Verbosity, ...) UE_LOG(LogTemp, Verbosity, __VA_ARGS__)
#endif
