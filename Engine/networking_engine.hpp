#pragma once
#include <variant>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include "event.hpp"
#include <player.hpp>
#include <functional>
#include "serialization.hpp"
#include "log.hpp"
#include <tuple>
#include <GameNetworkingSockets/steam/steamnetworkingsockets.h>
#include <type_traits>

struct ConnectionInfo;

enum class NetworkState {
	Offline,
	Server,
	ServerShuttingDown,
	ClientConnecting,
	Client,
	ClientDisconnecting
};

// Failures when initially attempting to connect to a server.
enum class ConnectionFailureReason: uint8_t {
	ConnectionRejectedByServer = 0,
	Unknown = 1
};

// Failures while already connected to a server.
enum class DisconnectionReason: uint8_t {
	TimedOut = 0,
	Unknown = 1
};

class Server;
class Client;

struct ConnectionAttemptParams {
	std::string ip; // include port, defaults to 0 if not specified.
	int timeout; // in ms
};

struct HostServerParams {
	unsigned port = 13337;
};

enum class PacketType : uint8_t {
	UserMessage = 0, // 1 byte PacketType, 4 byte uint channel, then serialized data
};

struct SendMessageParams {
	// If !reliable:
	// the message may not arrive
	// the message may arrive out of order relative to other messages
	// the sent data's size MUST be less than 1024 bytes.
	bool reliable = true; 

	// disables Nagle's algorithm, sends packet instantly
	bool sendImmediately = false; 
};

class NetworkUserMessageConnection : public IConnection {
private:
	size_t connectionId;
	unsigned channel;
	friend class NetworkingEngine;
	static inline size_t lastId = 0;
public:
	~NetworkUserMessageConnection();
};

//struct UserMessageChannel {
	//unsigned channelId;

//};

class NetworkingEngine {
public:
	friend class NetworkUserMessageConnection;

	const NetworkState GetState() const;

	// if client, will only return local machine and server.
	// do not call if state is not client, server, or servershuttingdown.
	const std::vector<std::shared_ptr<Player>>& GetPlayers() const;

	// will return nullptr if offline.
	const std::shared_ptr<Player> GetLocalMachinePlayer() const;

	// will return nullptr if offline. Will return local machine if host.
	const std::shared_ptr<Player> GetServerPlayer() const;

	static NetworkingEngine& Get();
	void Update();

	// also returns true if in process of shutting down.
	bool IsHost() const;

	// also returns true if still connecting or disconnecting, be careful.
	bool IsClient() const;

	// client that can send data
	bool IsReadyClient() const;

	// state must be Offline. Changes state to Server. Never fails.
	// Note: connect all user channel events prior to connection completion to avoid missing early calls.
	void Host(HostServerParams params);
	
	// state must be Server or ServerShuttingDown (does nothing in the latter case). 
	// Changes state to ServerShuttingDown. Wait for onNetworkStateChange to fire with new state Offline before terminating process or rehosting/etc.
	// 	TODO: SERVERSHUTTINGDOWN doesn't actually work, it immediately goes to Offline.
	// Local process termination before this is complete is fine but will leave connected clients hanging until they timeout.
	void ShutdownServer();

	// state must be Client or ClientDisconnecting (does nothing in the latter case). 
	// Changes state to ClientDisconnecting. Wait for onNetworkStateChange to fire with new state Offline before terminating process or calling TryJoin()/Host().
	// TODO: CLIENTDISCONNECTING doesn't actually work, it immediately goes to Offline.
	// Local process termination before this is complete is fine but will leave server hanging until they timeout.
	void Disconnect(bool flushMessagesFirst = true);

	// server only, for obvious reasons.
	// if you want the connector to know why they've been kicked, send a message first.
	void KickPlayer(Player* who, bool flushMessagesFirst = true);

	// state must be Offline. 
	// Changes state to ClientConnecting. Never fails. Will fire onNetworkStateChange when connection attempt fails or succeeds.
	// On success, state will be set to Client.
	// If it fails, state will be set back to Offline and it will also fire onConnectionFailure.
	// Note: connect all user channel events prior to connection completion to avoid missing early calls.
	void TryJoin(ConnectionAttemptParams params);
	// state must be ClientConnecting.
	void CancelJoin();

	~NetworkingEngine();

	// All given values must be serializable.
	// IsReadyClient() must be true.
	// If !reliable, message may not arrive, or may arrive out of order relative to other messages, and the sent size MUST be less than 1024 bytes.
	template <typename... Ts>
	void SendUserMessageToHost(unsigned channel, SendMessageParams params, Ts...);

	// All given values must be serializable.
	// IsHost() must be true.
	// toWho must be connected and not the local machine player.
 	// If !reliable, message may not arrive, or may arrive out of order relative to other messages, and the sent size MUST be less than 1024 bytes.
	// May throw.
	template <typename... Ts>
	void SendUserMessageToClient(Player* toWho, unsigned channel, SendMessageParams params, Ts... v);

	// All given values must be serializable.
	// IsHost() must be true.
	// May throw.
	template <typename... Ts>
	void SendUserMessageToAllClients(unsigned channel, SendMessageParams params, Ts... v) {
		for (auto& p : GetPlayers()) {
			if (p != GetLocalMachinePlayer()) {
				SendUserMessageToClient(p.get(), channel, params, v...);
			}
		}
	}

	// TODO: bc stupid it deserializes the message seperately for each connection
	// setup connections BEFORE calling Host() or TryJoin() to avoid missing early messages.
	// Make sure to save the returned Connection object; like with events, on its destruction the callback function will be disconnected from the user message channel
	template <typename... Ts>
	Connection ConnectUserMessage(unsigned channel, std::function<void(Player*, Ts...)> callback) {
		if (!userEventChannels.contains(channel)) {
			userEventChannels[channel] = ReceivingChannelInfo{
				.channel = channel
			};
		}

		size_t connId = NetworkUserMessageConnection::lastId++;
		userEventChannels[channel].connected.emplace_back(connId, [callback, channel](Player* recFrom, uint8_t* data, size_t dataSize) {
			std::tuple<Ts...> deserialized;
			try {
				auto lambda = [&](auto& ...x) mutable {
					auto mutate = [&](auto& y) mutable {
						y = Deserialize<std::remove_reference_t<decltype(y)>>(data, dataSize);
						};
					(..., mutate(x)); 
				};

				std::apply(lambda, deserialized);
			}
			catch (...) {
				DebugLogError("Couldn't deserialize recieved data on channel ", channel);
				return;
			}
			std::tuple<Player*, Ts...> args = std::tuple_cat(std::tuple<Player*>(recFrom), deserialized);
			std::apply(callback, args);
			});

		NetworkUserMessageConnection* connIdPtr = new NetworkUserMessageConnection();
		connIdPtr->connectionId = connId;
		connIdPtr->channel = channel;
		return std::unique_ptr<NetworkUserMessageConnection>(connIdPtr);
	}
	
	// returns prior state and new state in that order.
	// Fired immediately.
	static inline Event<NetworkingEngine, NetworkState, NetworkState>& onNetworkStateChange = Event<NetworkingEngine, NetworkState, NetworkState>::New();
	static inline Event<NetworkingEngine, ConnectionFailureReason, std::optional<std::string>>& onConnectionAttemptFailure = Event<NetworkingEngine, ConnectionFailureReason, std::optional<std::string>>::New();

	// host only
	// fired immediately after player and connection objects are created
	static inline Event<NetworkingEngine, Player*>& onPlayerAdded = Event<NetworkingEngine, Player*>::New();

	// host only
	// fired immediately before connection objects are destroyed and player objects are removed from player list (also resulting in destruction if you don't save them)
	static inline Event<NetworkingEngine, Player*>& onPlayerRemoved = Event<NetworkingEngine, Player*>::New();
private:

	// first entry is always local machine
	std::vector<std::shared_ptr<Player>> players;

	// not populated for every player object; only remote peers that are still connected.
	std::unordered_map<Player*, ConnectionInfo*> playerConnections;

	struct ReceivingChannelInfo {
		unsigned channel;
		// pairs of (connection id, callback function)
		std::vector<std::pair<size_t, std::function<void(Player*, uint8_t*, size_t)>>> connected;
	};

	std::unordered_map<unsigned, ReceivingChannelInfo> userEventChannels;

	// Size is always >0 and the first entry is always the local machine.
	//std::vector<Player> players;

	void SetState(NetworkState newState);

	NetworkState state = NetworkState::Offline;
	// monostate for when offline
	std::variant<std::unique_ptr<Server>, std::unique_ptr<Client>, std::monostate> stateData = std::monostate();

	NetworkingEngine();
	NetworkingEngine(const NetworkingEngine&) = delete;

	static void SteamNetConnectionStatusChangedCallback(SteamNetConnectionStatusChangedCallback_t* pInfo);

	friend class Server;
	friend class Client;

	void HandleUserMessage(Player* fromWho, uint8_t* data, size_t size);
};

struct ConnectionInfo {
	HSteamNetConnection connection;
	Player* connectee; // may be nullptr TODO

	ConnectionInfo(HSteamNetConnection conn);
	~ConnectionInfo();

};

class Server {
public:
	Server(HostServerParams params);
	~Server();

	void UpdateServer();

	// TODO; more graceful variant/option to flushMessagesFirst
	void ShutdownServer();

	void KickPlayer(Player* who, bool flushMessagesFirst);
private:
	HSteamListenSocket listenSocket;
	std::vector<std::unique_ptr<ConnectionInfo>> connections;

	void HandleRecievedMessage(SteamNetworkingMessage_t* msg, Player* sender);
	static void SteamNetConnectionStatusChangedCallback(SteamNetConnectionStatusChangedCallback_t* pInfo);

	friend class NetworkingEngine; // only for the steam callback
};

class Client {
public:
	Client(ConnectionAttemptParams params);
	~Client();

	void UpdateClient();
	void Disconnect(bool flushMessagesFirst = true);
private:
	// connection to the remote server
	std::unique_ptr<ConnectionInfo> connection;

	void HandleRecievedMessage(SteamNetworkingMessage_t* msg);
	static void SteamNetConnectionStatusChangedCallback(SteamNetConnectionStatusChangedCallback_t* pInfo);

	friend class NetworkingEngine; // only for the steam callback
};


// All given values must be serializable.
// IsClient() must be true, and if !params.reliable && !IsReadyClient() then nothing will be sent.
// TODO: confirm that sending works for reliable packets when IsClient() but not IsReadyClient()
template<typename ...Ts>
inline void NetworkingEngine::SendUserMessageToHost(unsigned channel, SendMessageParams params, Ts ... v) {
	Assert(IsClient());

	size_t size = (SerializedSize(v) + ...) + SerializedSize((uint8_t)PacketType::UserMessage) + SerializedSize(channel);
	if (!params.reliable) Assert(size <= 1024);

	uint8_t* packet = reinterpret_cast<uint8_t*>(malloc(size));
	uint8_t* currentPos = packet;
	Serialize((uint8_t)PacketType::UserMessage, currentPos);
	Serialize(channel, currentPos);
	(..., Serialize(v, currentPos));

	std::unique_ptr<Client>& client = std::get<std::unique_ptr<Client>>(stateData);

	auto& connectionInfo = client->connection;

	int flags = params.reliable ? k_nSteamNetworkingSend_Reliable : k_nSteamNetworkingSend_Unreliable;
	if (params.sendImmediately) flags = flags | k_nSteamNetworkingSend_NoNagle;
	EResult sockError = SteamNetworkingSockets()->SendMessageToConnection(connectionInfo->connection, packet, (uint32_t)size, flags, nullptr);

	free(packet);

	if (sockError != EResult::k_EResultOK) {
		throw std::runtime_error("Sockets were mad! " + std::to_string(sockError));
	}
}

// All given values must be serializable.
// IsHost() must be true.
// toWho must not be the local machine player.
// May throw.
template<typename ...Ts>
inline void NetworkingEngine::SendUserMessageToClient(Player* toWho, unsigned channel, SendMessageParams params, Ts ...v) {
	Assert(IsHost());
	Assert(toWho->IsConnected());
	Assert(toWho != GetLocalMachinePlayer().get());
	size_t size = (SerializedSize(v) + ...) + SerializedSize((uint8_t)PacketType::UserMessage) + SerializedSize(channel);
	if (!params.reliable) Assert(size <= 1024);

	uint8_t* packet = reinterpret_cast<uint8_t*>(malloc(size));
	uint8_t* currentPos = packet;
	Serialize((uint8_t)PacketType::UserMessage, currentPos);
	Serialize(channel, currentPos);
	(..., Serialize(v, currentPos));

	std::unique_ptr<Server>& server = std::get<std::unique_ptr<Server>>(stateData);
	
	auto connectionInfo = playerConnections.at(toWho);

	int flags = params.reliable ? k_nSteamNetworkingSend_Reliable : k_nSteamNetworkingSend_Unreliable;
	if (params.sendImmediately) flags = flags | k_nSteamNetworkingSend_NoNagle;
	EResult sockError = SteamNetworkingSockets()->SendMessageToConnection(connectionInfo->connection, packet, (uint32_t)size, flags, nullptr);
	//DebugLogInfo("Sent to client on channel ", channel);
	free(packet);

	if (sockError != EResult::k_EResultOK) {
		DebugLogError("Sockerror ", sockError);
		throw std::runtime_error("Sockets were mad! " + std::to_string(sockError));
	}
}
