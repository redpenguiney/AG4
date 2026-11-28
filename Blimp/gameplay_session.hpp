#pragma once
#include <vector>
#include <memory>
#include "body.hpp"
#include <event.hpp>
#include <utility.hpp>
#include <unordered_map>
#include <string>
#include <optional>
#include <transform_sync.hpp>
#include "chat.hpp"

class Body;
class Gameobject;
class Player;
class GameState;

struct SerializedPlayerInfo {
	std::string username;
	TransformSyncId syncId;
	int playerId;
};

struct ClientInitializationData {
	SerializedPlayerInfo client;
	SerializedPlayerInfo server;
};

struct ServerInitializationData {
	std::string serverUsername;
	std::optional<std::string> password;
};

// client sends this data to server when they want to join
struct ClientJoinMessage {
	std::string clientUsername;
	std::optional<std::string> password;
};

// server will respond with this packet a 
struct ServerJoinRequestResponse {
	std::optional<std::string> reasonForRejection; // if nullopt, client is let in, otherwise the client has also been kicked and the rest of the packet is undefined.

	int clientPlayerId = 0;
	TransformSyncId clientBodySyncId = 0;

	std::string hostUsername;
	int hostPlayerId = 0;
	TransformSyncId hostBodySyncId = 0;
};

class PlayerInfo {
public:
	//SerializedPlayerInfo GetSerialized();
	std::string GetUsername() const;
	Player* GetPlayer() const;
	bool CanExecuteCommands() const;
	Body* GetBody() const;

private:
	friend class GameplaySession;

	std::string username = "[unknown]";

	int id = -1;
	TransformSyncId bodySyncId = 0;
	Player* player = nullptr; // will be nullptr if we're a client and this player isn't us or the server

	// only used on server; client gets player ids from server
	static inline int lastId = 0;

	std::unique_ptr<Body> body;
};

// Stores all the gameplay stuff whose lifetime goes from when you hit host/join to when you shutdown/disconnect.
class GameplaySession {
public:
	// client-only
	GameplaySession(GameState* state, const ClientInitializationData data);

	// server-only
	GameplaySession(GameState* state, const ServerInitializationData data);
	~GameplaySession();

	// sets username of local machine
	void SetUsername(std::string name);

	Chat chat;

	std::vector<std::shared_ptr<Gameobject>> staticObjects;
	std::vector<std::shared_ptr<Gameobject>> dynamicObjects;
	//std::vector<std::unique_ptr<Body>> bodies;

	std::shared_ptr<Camera> worldcam;

	// any connections you want to last for only the duration of the gameplay session should be stored here.
	std::vector<Connection> connections;

	// returns nullptr if doesn't exist
	const PlayerInfo* GetPlayerInfoForPlayer(Player* player) const;
	const std::unordered_map<int, PlayerInfo>& GetPlayers() const;
	PlayerInfo& GetLocalPlayerInfo();

	// server only
	IdProvider transformSyncIdProvider;

	GameState* const state;

	constexpr static unsigned CLIENT_INITIALIZATION_CHANNEL = 1005;
	constexpr static unsigned USERNAME_IDENTIFICATION_CHANNEL = 1000;
	constexpr static unsigned DECLARE_PLAYER_CHANNEL = 1006;

private:
	// private for security
	// TO FUTURE EMPLOYERS THAT IS A JOKE
	// TODO: don't do this good lord
	std::optional<std::string> password;

	GameplaySession(GameState* state);

	int localPlayerId = -1;
	std::unordered_map<int, PlayerInfo> players;

	

	std::unique_ptr<Body> MakeLocalBody(TransformSyncId syncId);
	std::unique_ptr<Body> MakeRemoteBody(TransformSyncId syncId, Player* forWho);
};

template <>
inline size_t SerializedSize(const ClientJoinMessage& v) {
	return SerializedSize(v.clientUsername) + SerializedSize(v.password);
}

template <>
inline void Serialize(const ClientJoinMessage& val, uint8_t*& currentLocation) {
	Serialize(val.clientUsername, currentLocation);
	Serialize(val.password, currentLocation);
}

template <>
inline ClientJoinMessage Deserialize(uint8_t*& currentLocation, size_t& bytesRemaining) {
	ClientJoinMessage out;
	out.clientUsername = Deserialize<std::string>(currentLocation, bytesRemaining);
	out.password = Deserialize<std::optional<std::string>>(currentLocation, bytesRemaining);
	return out;
}

template <>
inline size_t SerializedSize(const ServerJoinRequestResponse& v) {
	if (v.reasonForRejection.has_value()) {
		return SerializedSize(v.reasonForRejection);
	}
	else {
		return SerializedSize(v.reasonForRejection)
			+ SerializedSize(v.clientPlayerId)
			+ SerializedSize(v.clientBodySyncId)
			+ SerializedSize(v.hostUsername)
			+ SerializedSize(v.hostPlayerId)
			+ SerializedSize(v.hostBodySyncId);
	}
}

template <>
inline void Serialize(const ServerJoinRequestResponse& val, uint8_t*& currentLocation) {
	Serialize(val.reasonForRejection, currentLocation);
	if (!val.reasonForRejection.has_value()) {
		Serialize(val.clientPlayerId, currentLocation);
		Serialize(val.clientBodySyncId, currentLocation);
		Serialize(val.hostUsername, currentLocation);
		Serialize(val.hostPlayerId, currentLocation);
		Serialize(val.hostBodySyncId, currentLocation);
	}
}

template <>
inline ServerJoinRequestResponse Deserialize(uint8_t*& currentLocation, size_t& bytesRemaining) {
	ServerJoinRequestResponse out;
	out.reasonForRejection = Deserialize<std::optional<std::string>>(currentLocation, bytesRemaining);
	if (!out.reasonForRejection.has_value()) {
		out.clientPlayerId = Deserialize<int>(currentLocation, bytesRemaining);
		out.clientBodySyncId = Deserialize<TransformSyncId>(currentLocation, bytesRemaining);
		out.hostUsername = Deserialize<std::string>(currentLocation, bytesRemaining);
		out.hostPlayerId = Deserialize<int>(currentLocation, bytesRemaining);
		out.hostBodySyncId = Deserialize<TransformSyncId>(currentLocation, bytesRemaining);
	}
	return out;
}