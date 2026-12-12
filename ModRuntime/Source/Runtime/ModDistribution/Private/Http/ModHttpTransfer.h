// Copyright (c) 2026 Nelaric Contributors
/** @file ModHttpTransfer.h
 * @brief Owns the response stream and the handoff from UE HTTP threads to
 * the game-thread operation.
 */
#pragma once

#include "ModHttpUrl.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"
#include "Interfaces/IHttpRequest.h"
#include "Templates/UniquePtr.h"

#include <atomic>

namespace Mod::Distribution::Http
{
/** @brief A retry retains the same caller-owned destination. No server field
 * can supply a local path.
 */
struct FDownloadTarget
{
	/// Empty for requests with a bounded in-memory response.
	FString Path;

	/// Declared archive size, or zero when unknown.
	int64 Size = 0;

	/** @brief Strong ETag or Last-Modified value for If-Range, scoped to the
	 * current operation.
	 */
	FString Validator;

	/// Disregard a stale prefix on the next attempt.
	bool bRestart = false;
};

/** @brief Reasons a response cannot be consumed even if the underlying HTTP
 * transport succeeded.
 */
enum class EReceiveError : uint8
{
	/// No local or protocol error.
	None,
	/// The final origin differs from the selected endpoint.
	Redirect,
	/// The response cannot extend the local prefix.
	InvalidRange,
	/// The representation or declared size is unsuitable for a package.
	InvalidPayload,
	/// Opening, writing or flushing the destination failed.
	FileWrite,
	/// The in-memory response exceeded its limit.
	TooLarge
};

/// Terminal state transferred to the game thread once the stream has closed.
struct FReply
{
	/// Final HTTP status, or zero on transport failure before any response.
	int32 Status = 0;

	/// UE completed the transport, independently of the HTTP status.
	bool bConnected = false;

	/// First failure detected while consuming the response.
	EReceiveError Error = EReceiveError::None;

	/// Delay in seconds requested by the service, zero when unspecified.
	int32 RetryAfter = 0;

	/// Updated range validator for a retry of the current file.
	FString Validator;

	/** @brief Catalog or upload reply. Package bytes are written directly to the
	 * requested path.
	 */
	TArray<uint8> Body;
};

/** @brief One HTTP attempt. Its delegates share this object but retain no
 * owning reference back to the request.
 * @invariant Game-thread progress reads never wait for disk writes.
 * Cancellation serializes with file access.
 */
class FTransfer final : public TSharedFromThis<FTransfer>
{
public:
	/** @brief Installs the response stream, progress reporting and range headers
	 * before ProcessRequest.
	 * @pre Call once on the game thread with a validated endpoint and a
	 * caller-reserved file, if any.
	 * @validation Inspects the existing prefix. Falls back to a full GET if it
	 * cannot be resumed.
	 * @failure Returns false if the backend cannot stream. The caller must not
	 * start that request.
	 * @param Destination Local output reserved for this operation.
	 * @param Endpoint Validated endpoint for this operation.
	 * @param Request Parameters for the current operation.
	 * @return True when the request can begin streaming.
	 */
	bool Attach(const FHttpRequestRef& Request, FEndpoint Endpoint, FDownloadTarget Destination);

	/** @brief Closes the response stream and prevents any future writes,
	 * including late callbacks.
	 * @post The caller may release the destination. Safe to call again.
	 */
	void Stop();

	/** @brief Transfers the completed reply to the game thread if available.
	 * @pre Stop polling after the first true result.
	 * @retval false The request is still processing.
	 * @param Out Destination for the decoded value or transferred bytes.
	 */
	bool TakeReply(FReply& Out);

	/** @brief Current local byte count including a resumed prefix, or response
	 * bytes for an in-memory reply.
	 */
	std::atomic<int64> Received{0};

	/// Expected whole representation length in bytes, zero when unknown.
	std::atomic<int64> Total{0};

	/// Upload progress in bytes, as reported by UE.
	std::atomic<int64> Sent{0};

private:
	/** @brief Sets Range and If-Range for the reserved file, retaining an
	 * overlap when no validator is available.
	 * @param Request Parameters for the current operation.
	 */
	void PrepareRange(IHttpRequest& Request);

	/** @brief Collects response headers before the first body callback,
	 * preserving duplicate framing errors.
	 * @param Key Field name in the source object.
	 * @param Value Field value being read or written.
	 */
	void ReceiveHeader(const FString& Key, const FString& Value);

	/** @brief Checks the effective URL and routes bytes to a bounded reply or
	 * the download writer.
	 * @param Bytes Data buffer for this operation.
	 * @param EffectiveUrl Actual response location after redirects.
	 * @param Length Number of bytes in this chunk.
	 * @return True to keep receiving the response.
	 */
	bool Receive(const FString& EffectiveUrl, const uint8* Bytes, int64 Length);

	/** @brief Validates status, encoding, length and range before opening the
	 * caller's file.
	 * @return True if the output stream is ready.
	 */
	bool BeginFile();

	/** @brief Compares any requested overlap and writes only new package bytes.
	 * The stream lock must be held.
	 * @param Bytes Data buffer for this operation.
	 * @param Length Number of bytes in this chunk.
	 * @return True if the destination accepted the entire chunk.
	 */
	bool WriteFile(const uint8* Bytes, int64 Length);

	/** @brief Flushes the file before publishing the result. Late completion
	 * after cancellation is ignored.
	 * @param EffectiveUrl Actual response location after redirects.
	 * @param Response HTTP response received from the service.
	 * @param bConnected Whether the transport succeeded.
	 */
	void Finish(const FString& EffectiveUrl, const FHttpResponsePtr& Response, bool bConnected);

	/// Request target used to validate the effective URL before accepting content.
	FEndpoint Target;
	/// Sole destination and validator snapshot for this attempt.
	FDownloadTarget Download;
	/** @brief Serializes callbacks, file closure and cancellation across
	 * platform HTTP threads.
	 */
	FCriticalSection Mutex;
	/// No further stream activity is permitted after cancellation or completion.
	bool bClosed = false;
	/// Publishes the completed Reply to the game thread.
	std::atomic<bool> bReady{false};
	/// Terminal state assembled by HTTP delegates until published.
	FReply Reply;
	/// Untrusted response headers used to validate the representation.
	TMap<FString, FString> Headers;
	/// Absolute first byte requested, including any overlap.
	int64 RangeStart = 0;
	/** @brief Previously written suffix used when resuming across operations
	 * without a cached validator.
	 */
	TArray<uint8> Overlap;
	/// Number of matching bytes in the suffix so far.
	int32 Compared = 0;
	/// Exclusive handle opened only after accepting a package response.
	TUniquePtr<IFileHandle> File;
};
} // namespace Mod::Distribution::Http
