// Copyright (c) 2026 Nelaric Contributors
/** @file WorkshopCallbacks.h
 * @brief Steam-to-game-thread delivery for ModDistributionSteam.
 * @details The host owns callback dispatch, which may run on its online
 * thread. Only copied result data crosses that boundary.
 */
#pragma once

#include "WorkshopCatalog.h"

#include <atomic>

namespace Mod::Distribution::Steam
{
/** @brief Stores one typed Steam call result until the game thread reads it.
 * @tparam TReply Steam call result containing an EResult field.
 * @pre Bind at most one outstanding call per receiver.
 * @details The SDK receiver unregisters before its destination is destroyed.
 */
template <typename TReply> class TWorkshopCall final
{
public:
	/** @brief Registers a pending call with the host's Steam callback pump.
	 * @param Call Valid, unconsumed handle returned by ISteamUGC.
	 * @pre First use or the previous reply has already been consumed.
	 */
	void Bind(SteamAPICall_t Call)
	{
		bReady.store(false);
		Receiver.Set(Call, this, &TWorkshopCall::Capture);
	}

	/** @brief Checks for a reply without pumping Steam or blocking.
	 * @return True after the full result has been published.
	 */
	bool IsReady() const
	{
		return bReady.load();
	}

	/** @brief Borrows the latest reply on the game thread.
	 * @pre IsReady returned true.
	 * @return Result valid until the next Bind or destruction.
	 */
	const TReply& Get() const
	{
		return Reply;
	}

private:
	/** @brief Copies transient callback data on the Steam dispatch thread.
	 * @param Value SDK-owned reply, possibly absent on failure.
	 * @param bIOFailure Steam could not deliver a valid response.
	 * @post An I/O failure cannot expose a previous successful reply.
	 */
	void Capture(TReply* Value, bool bIOFailure)
	{
		if (bIOFailure || !Value)
		{
			Reply = {};
			Reply.m_eResult = k_EResultIOFailure;
		}
		else
		{
			Reply = *Value;
		}
		bReady.store(true);
	}

	/// Written only by the Steam callback before publishing readiness.
	TReply Reply{};

	/// Synchronizes the copy with game-thread consumption.
	std::atomic<bool> bReady{false};

	/// Unregisters an outstanding listener on cancellation or shutdown.
	CCallResult<TWorkshopCall, TReply> Receiver;
};

/** @brief Filters the global DownloadItem broadcast by application and item.
 * @pre Use once per request. Identifiers are immutable after registration.
 */
class FWorkshopDownload final
{
public:
	/** @brief Registers before starting the download to avoid lost events.
	 * @param App Running application.
	 * @param Item Previously resolved Workshop file for this application.
	 * @pre Called once on the game thread.
	 */
	void Listen(AppId_t App, PublishedFileId_t Item)
	{
		AppId = App;
		ItemId = Item;
		Receiver.Register(this, &FWorkshopDownload::Capture);
	}

	/** @brief Obtains the first matching completion on the game thread.
	 * @return No value while waiting, otherwise the actual Steam result.
	 */
	TOptional<EResult> GetResult() const
	{
		const int32 Result = Received.load();
		if (Result == INDEX_NONE)
		{
			return {};
		}
		return static_cast<EResult>(Result);
	}

private:
	/** @brief Retains only the first matching host callback.
	 * @param Value Borrowed Steam broadcast for any application or item.
	 */
	void Capture(DownloadItemResult_t* Value)
	{
		if (Value && Value->m_unAppID == AppId && Value->m_nPublishedFileId == ItemId)
		{
			int32 Pending = INDEX_NONE;
			Received.compare_exchange_strong(Pending, static_cast<int32>(Value->m_eResult));
		}
	}

	/// Running application at registration.
	AppId_t AppId = k_uAppIdInvalid;

	/// Exact Workshop file selected by the resolved listing.
	PublishedFileId_t ItemId = k_PublishedFileIdInvalid;

	/// First result, or INDEX_NONE before delivery.
	std::atomic<int32> Received{INDEX_NONE};

	/// Registered only during a real DownloadItem request.
	CCallbackManual<FWorkshopDownload, DownloadItemResult_t> Receiver;
};
} // namespace Mod::Distribution::Steam
