// Copyright (c) 2026 Nelaric Contributors
/** @file ModExtensionSession.h
 * @brief Defines session state associated with active Mods.
 * @details Part of the ModAPI module.
 */
#pragma once

#include "CoreMinimal.h"

class UModExtensionSubsystem;
class UNetConnection;
struct FURL;

namespace Mod::Extension
{
/** @brief Game Thread handshake on UE's pending connection.
 *
 * @details Login compares the admitted gameplay releases before Welcome.
 * The client checks the map and confirms its ready plan before Join.
 */
class MODAPI_API FModNetworkHandshake
{
public:
	/** @brief Fingerprints the generated host API, Hook, and Event contracts.
	 * @return Text result for contract digest.
	 */
	static FString GetContractDigest();
	/** @brief Builds the UMF option sent in the client's login request.
	 * @param Extensions Ready World plan, or null to resolve mounted packages.
	 * @return A versioned gameplay release identity, or empty when no
	 * valid local release can be resolved.
	 */
	static FString MakeLoginOption(const UModExtensionSubsystem* Extensions);
	/** @brief Compares the client's login identity with the ready World.
	 * @param Extensions Ready server World plan.
	 * @param Options UE login options carrying the UMF option.
	 * @param Error Receives the admission diagnostic on rejection.
	 * @return True when protocol, network version and gameplay releases
	 * are compatible.
	 */
	static bool VerifyLogin(const UModExtensionSubsystem& Extensions, const FString& Options, FString& Error);
	/** @brief Sends the server's plan before UE sends Welcome.
	 * @param Extensions Extensions supplied for the current operation.
	 * @param Connection Connection supplied for the current operation.
	 * @return True on success, or false when the operation cannot complete.
	 */
	static bool SendPlan(const UModExtensionSubsystem& Extensions, UNetConnection& Connection);
	/** @brief Handles a pending connection's server plan control message.
	 * @param Connection Pending peer that sent this plan.
	 * @param Message UE game-specific control message kind.
	 * @param Value Version, map package and gameplay digest in one record.
	 * @param Error Receives the diagnostic when a recognized plan is rejected.
	 * @return True when this is a plan message, including invalid plans.
	 */
	bool ReceivePlan(UNetConnection& Connection, uint8 Message, const FString& Value, FString& Error);
	/** @brief Checks the pending plan against the peer and map to load.
	 * @param Connection Peer whose plan was received.
	 * @param URL UE travel destination.
	 * @param Digest Receives the approved server plan digest on success.
	 * @param Error Receives the diagnostic if the peer or map differs.
	 * @return True when the pending plan matches this travel request.
	 */
	bool GetExpectedPlan(const UNetConnection& Connection, const FURL& URL, FString& Digest, FString& Error) const;
	/** @brief Confirms the ready client plan to the server on the pending
	 * connection.
	 * @param Extensions Extensions supplied for the current operation.
	 * @param Connection Connection supplied for the current operation.
	 * @param Digest Digest supplied for the current operation.
	 * @return True on success, or false when the operation cannot complete.
	 */
	static bool ConfirmPlan(const UModExtensionSubsystem& Extensions, UNetConnection& Connection,
	                        const FString& Digest);
	/** @brief Handles the acknowledgment of a ready server plan.
	 * @param Extensions Server World plan to compare against.
	 * @param Message UE game-specific control message kind.
	 * @param Value Client-reported plan digest.
	 * @param bAccepted Receives validity for a recognized acknowledgment.
	 * @return True when the message is an acknowledgment.
	 */
	static bool ReceiveAcknowledgment(const UModExtensionSubsystem& Extensions, uint8 Message, const FString& Value,
	                                  bool& bAccepted);
	/// Clears the plan when the pending join ends or fails.
	void Reset();

private:
	/// Weak Unreal object reference for the peer in the mod network handshake.
	TWeakObjectPtr<UNetConnection> Peer;
	/// Records the expected map selected for the mod network handshake.
	FString ExpectedMap;
	/// Digest of the expected input.
	FString ExpectedDigest;
};
} // namespace Mod::Extension
