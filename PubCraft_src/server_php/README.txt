Upload index.php to any PHP hosting (e.g. InfinityFree, pubcraft.gt.tc). PHP 7+, no extensions, no database.
The script creates ./data itself (make sure the folder is writable).

How it works (nobody needs a public IP or port forwarding):
  player  ->  index.php (relay)  ->  PubCraftServer.exe / hosting PC   and back.
Both the player and the PC only make outgoing HTTPS requests to index.php,
which queues the bytes in files and hands them to the other side.

Game side:
  Host:  start a server from the game (room code field) or run
         PubCraftServer.exe [port] [world] [room] [https://your-site/index.php]
  Join:  enter the same room code and press JOIN ROOM.

Note: this is polling (about 10 requests per second per connected person), so free
hosts with a daily hit limit will only carry a short session. Raise RELAY_POLL_MS in
src/relay.hpp to trade latency for fewer requests.
