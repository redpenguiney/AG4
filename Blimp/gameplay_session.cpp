#include "game_state.hpp"
#include "debug_prefabs.hpp"
#include <window.hpp>
#include <mainloop.hpp>
#include "chat.hpp"
#include <transform_sync.hpp>

GameState::GameState() {}

void GameState::MakeGameplaySession(ClientInitializationData data) {

	currentSession = std::make_unique<GameplaySession>(this, data);

	SharedGameplaySessionElements();

}

void GameState::MakeGameplaySession(ServerInitializationData data) {

	currentSession = std::make_unique<GameplaySession>(this, data);

	SharedGameplaySessionElements();

}

void GameState::SharedGameplaySessionElements()
{
	Mainloop::Get().physicsPaused = false;

	for (auto& obj : BuildPit({ 0, -10, 0 }, { 100, 10, 100 }, 0.2f, 1.0f)) {
		currentSession->staticObjects.emplace_back(obj);
	}
}

GameplaySession::GameplaySession(GameState* state, const ClientInitializationData data) : GameplaySession(state) {
	auto& NE = NetworkingEngine::Get();
	
	Assert(NE.IsClient());

	localPlayerId = data.client.playerId;
	PlayerInfo localPlayerInfo;
	localPlayerInfo.id = localPlayerId;
	localPlayerInfo.username = data.client.username;
	localPlayerInfo.bodySyncId = data.client.syncId;
	localPlayerInfo.player = NE.GetLocalMachinePlayer().get();
	localPlayerInfo.body = MakeLocalBody(localPlayerInfo.bodySyncId);
	players.emplace(localPlayerId, std::move(localPlayerInfo));

	auto serverPlayerId = data.server.playerId;
	PlayerInfo serverPlayerInfo;
	serverPlayerInfo.id = serverPlayerId;
	serverPlayerInfo.username = data.server.username;
	serverPlayerInfo.bodySyncId = data.server.syncId;
	serverPlayerInfo.player = NE.GetServerPlayer().get();
	serverPlayerInfo.body = MakeRemoteBody(serverPlayerInfo.bodySyncId, serverPlayerInfo.player);
	players.emplace(serverPlayerId, std::move(serverPlayerInfo));

	connections.push_back(NE.ConnectUserMessage<std::vector<int>, std::vector<TransformSyncId>>(DECLARE_PLAYER_CHANNEL, std::function([&NE, this](Player* sender, std::vector<int> ids, std::vector<TransformSyncId> syncIds) {
		std::unordered_set<int>  playersThatAreGoneNow;
		for (auto& [i, _] : players) playersThatAreGoneNow.insert(i);

		//players[ids.at(0)] = PlayerInfo{ .id = ids.at(0), .player = NE.GetLocalMachinePlayer().get() };
		//players[ids.at(1)] = PlayerInfo{ .id = ids.at(1), .player = NE.GetServerPlayer().get() };
		for (int i = 0; i < ids.size(); i++) {
			playersThatAreGoneNow.erase(i);
			if (!players.contains(ids[i])) {
				PlayerInfo info;
				info.id = ids[i];
				info.player = nullptr;
				if (i == 0) {
					info.player = NE.GetLocalMachinePlayer().get();
					info.body = MakeLocalBody(syncIds[i]);
				}
				else if (i == 1) info.player = NE.GetServerPlayer().get();

				if (i != 0) {
					info.body = MakeRemoteBody(syncIds[i], players[ids[i]].player);
				}

				players[info.id] = std::move(info);
				chat.LogMessage(players[ids[i]].GetUsername() + " has connected.");
			}
		}

		for (int id : playersThatAreGoneNow) {
			chat.LogMessage(players[id].GetUsername() + " has disconnected.");
			players.erase(id);
		}
		})));

	connections.push_back(NE.ConnectUserMessage<int, std::string>(USERNAME_IDENTIFICATION_CHANNEL, std::function([this](Player*, int idRenamed, std::string newUsername) {
		if (!players.contains(idRenamed)) {
			DebugLogError("Can't rename id ", idRenamed, " because no such player.");
			return;
		}

		std::string priorName = players.at(idRenamed).GetUsername();
		players.at(idRenamed).username = newUsername;
		// TODO: fire event for this
		chat.LogMessage(priorName + " has been renamed to " + players.at(idRenamed).GetUsername());
		})));
}

GameplaySession::GameplaySession(GameState* state, const ServerInitializationData data) : GameplaySession(state) {
	auto& NE = NetworkingEngine::Get();
	Assert(NE.IsHost());

	password = data.password;

	// declare PlayerInfo for the local machine
	localPlayerId = PlayerInfo::lastId++;
	PlayerInfo localPlayerInfo;
	localPlayerInfo.id = localPlayerId;
	localPlayerInfo.username = data.serverUsername;
	localPlayerInfo.bodySyncId = transformSyncIdProvider.GetId();
	localPlayerInfo.player = NE.GetLocalMachinePlayer().get();
	localPlayerInfo.body = MakeLocalBody(localPlayerInfo.bodySyncId);
	players.emplace(localPlayerId, std::move(localPlayerInfo));

	auto declarePlayers = [&NE, this]() {
		// get all players on the same page regarding who is online
		auto sendParams = SendMessageParams();

		for (auto& [_, playerInfo] : players) {
			if (playerInfo.player == NE.GetLocalMachinePlayer().get()) continue;

			std::vector<int> playerIds;
			std::vector<TransformSyncId> playerBodySyncIds;
			playerIds.push_back(playerInfo.id); // tell the client their id
			playerBodySyncIds.push_back(playerInfo.bodySyncId);
			playerIds.push_back(localPlayerId); // tell the client the server's id
			playerBodySyncIds.push_back(players[localPlayerId].bodySyncId);

			// tell the client about all other clients
			for (auto& [_, otherPlayerInfo] : players) {
				if (playerInfo.id != otherPlayerInfo.id && otherPlayerInfo.id != localPlayerId) {
					playerIds.push_back(otherPlayerInfo.id);
					playerBodySyncIds.push_back(otherPlayerInfo.bodySyncId);
				}
			}

			NE.SendUserMessageToClient(playerInfo.player, DECLARE_PLAYER_CHANNEL, sendParams, playerIds, playerBodySyncIds);
		}
		};

	// TODO: for the love of god don't send plaintext passwords over the network
	connections.push_back(NE.ConnectUserMessage <ClientJoinMessage> (CLIENT_INITIALIZATION_CHANNEL, std::function([&NE, this, declarePlayers](Player* connectee, ClientJoinMessage msg) {
		if (password.has_value() && password != msg.password) {
			DebugLogInfo("Someone tried to join without the password. Kill them.");
			ServerJoinRequestResponse response;
			response.reasonForRejection = "Incorrect password or no password was provided.";
			NE.SendUserMessageToClient(connectee, CLIENT_INITIALIZATION_CHANNEL, SendMessageParams(), response);
			NE.KickPlayer(connectee, "Incorrect password or no password was provided.");
			return;
		}
		else {
			int playerId = PlayerInfo::lastId++;
			PlayerInfo newInfo;
			newInfo.id = playerId;
			newInfo.bodySyncId = transformSyncIdProvider.GetId();
			newInfo.player = connectee;
			newInfo.username = msg.clientUsername;
			players.emplace(playerId, std::move(newInfo));
			chat.LogMessage(players[playerId].GetUsername() + " has connected.");

			ServerJoinRequestResponse response;
			response.reasonForRejection = std::nullopt;

			response.hostUsername = players.at(localPlayerId).GetUsername();
			response.hostBodySyncId = players.at(localPlayerId).bodySyncId;
			response.hostPlayerId = localPlayerId;
			response.clientPlayerId = playerId;
			response.clientBodySyncId = players[playerId].bodySyncId;

			NE.SendUserMessageToClient(connectee, CLIENT_INITIALIZATION_CHANNEL, SendMessageParams(), response);
			TransformSyncManager::Get().playersToSync.insert(connectee);

			declarePlayers();
			players[playerId].body = MakeRemoteBody(players[playerId].bodySyncId, connectee);

			DebugLogInfo("WE LET THEM IN");
		}
	})));

	connections.push_back(NE.onPlayerAdded.Connect([this](NetworkingEngine*, Player* newPlayer) {

		DebugLogInfo("Someone has connected. Will they pass authentication?");

		}));
	connections.push_back(NE.onPlayerRemoved.Connect([this, declarePlayers](NetworkingEngine*, Player* playerThatLeft) {
		int leftId = -1;
		for (auto& [id, playerInfo] : players) {
			if (playerInfo.player == playerThatLeft) {
				leftId = id;
				break;
			}
		}
		if (leftId == -1) {
			DebugLogInfo("Goofy player left before completing initialization.");
			return;
		}

		chat.LogMessage(players[leftId].GetUsername() + " has disconnected.");
		transformSyncIdProvider.ReturnId(players[leftId].bodySyncId);
		players.erase(leftId);
		declarePlayers();
		}));

	connections.push_back(NE.ConnectUserMessage<std::string>(USERNAME_IDENTIFICATION_CHANNEL, std::function([&NE, this](Player* who, std::string newUsername) {
		int idRenamed = -1;
		for (auto& [id, info] : players) {
			if (info.player == who) {
				idRenamed = info.id;
				break;
			}
		}
		if (!players.contains(idRenamed)) {
			DebugLogError("Can't rename id ", idRenamed, " because no such player.");
			return;
		}

		std::string priorName = players.at(idRenamed).GetUsername();
		players.at(idRenamed).username = newUsername;
		// TODO: fire event for this
		chat.LogMessage(priorName + " has been renamed to " + players.at(idRenamed).GetUsername());

		// tell everyone else this renaming occurred
		for (auto& [id, info] : players) {
			if (info.player != NE.GetLocalMachinePlayer().get() && info.player != who) {
				NE.SendUserMessageToClient<int, std::string>(info.player, USERNAME_IDENTIFICATION_CHANNEL, SendMessageParams(), idRenamed, newUsername);
			}
		}
		})));
}

GameplaySession::GameplaySession(GameState* s) : state(s), chat(this) {

	chat.SetVisible(true);

	auto freecam = GetFreecam();	

	connections.push_back(Window::Get().postInputProccessing.Connect([this, freecam](Window*) {
		if (Window::Get().PRESS_BEGAN_KEYS.contains(InputType::F)) {
			if (!worldcam || GraphicsEngine::Get().currentCamera == worldcam) {
				GraphicsEngine::Get().currentCamera = freecam;
			}
			else {
				GraphicsEngine::Get().currentCamera = worldcam;
			}
		}
		else if (Window::Get().PRESS_BEGAN_KEYS.contains(InputType::Space)) {
			Mainloop::Get().physicsPaused = !Mainloop::Get().physicsPaused;
		}
		else if (Window::Get().PRESS_BEGAN_KEYS.contains(InputType::P)) {
			//DebugLogInfo("Sending " + std::to_string(NetworkingEngine::Get().IsClient()));
			//chat.SendMessage("Hello, world! client=" + std::to_string(NetworkingEngine::Get().IsClient()));
		}
		}));

	connections.push_back(Mainloop::Get().prePhysics.Connect([this](Mainloop*, float dt) {
		TransformSyncManager::Get().PrePhysics();
		}));
	
}

GameplaySession::~GameplaySession() {
	DebugLogInfo("Killing game session.");
}

void GameplaySession::SetUsername(std::string name) {
	players[localPlayerId].username = name;
	
	auto& NE = NetworkingEngine::Get();
	if (NE.IsHost()) {
		NE.SendUserMessageToAllClients<int, std::string>(USERNAME_IDENTIFICATION_CHANNEL, SendMessageParams(), players[localPlayerId].id, name);
	}
	else {
		NE.SendUserMessageToHost<std::string>(USERNAME_IDENTIFICATION_CHANNEL, SendMessageParams(), name);
	}
}

const PlayerInfo* GameplaySession::GetPlayerInfoForPlayer(Player* player) const
{
	for (auto& [_, info] : players) {
		if (info.player == player) return &info;
	}
	return nullptr;
}

const std::unordered_map<int, PlayerInfo>& GameplaySession::GetPlayers() const {
	return players;
}

PlayerInfo& GameplaySession::GetLocalPlayerInfo() {
	return players.at(localPlayerId);
}

std::unique_ptr<Body> GameplaySession::MakeLocalBody(TransformSyncId syncId) {
	DebugLogInfo("Local body ", syncId, ": server = ", NetworkingEngine::Get().IsHost());
	BodyCreateParams bp;
	bp.syncId = syncId;
	auto localController = std::make_unique<LocalPlayerController>();
	worldcam = localController->camera;
	GraphicsEngine::Get().currentCamera = worldcam;
	auto b = new Body(std::move(localController), bp);
	//b->SetPos({ 0, 8, 0 });
	return std::unique_ptr<Body>(b);
}

std::unique_ptr<Body> GameplaySession::MakeRemoteBody(TransformSyncId syncId, Player* forWho) {
	DebugLogInfo("Remote body ", syncId, ": server = ", NetworkingEngine::Get().IsHost());
	BodyCreateParams bp;
	bp.syncId = syncId;
	auto remoteController = std::make_unique<RemotePlayerController>(forWho);
	auto b = new Body(std::move(remoteController), bp);
	//b->SetPos({ 5, 8, 0 });
	return std::unique_ptr<Body>(b);
}

std::string PlayerInfo::GetUsername() const {
	return username + " (id " + std::to_string(id) + ")";
	//return "Player_" + std::to_string(id);
}

Player* PlayerInfo::GetPlayer() const {
	return player; 
}

bool PlayerInfo::CanExecuteCommands() const { 
	return true; // TODO: have permissions system
}

Body* PlayerInfo::GetBody() const {
	return body.get();
}
