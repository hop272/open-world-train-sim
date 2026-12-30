# Contributing

Open World Train Sim is a hobby project. Small, focused pull requests are the
easiest to review and merge.

## How to send a change

1. Branch from `main`.
2. Make one small change per pull request.
3. Run these checks before you open the pull request:

   ```sh
   bash godot/tools/build_native.sh
   GODOT_CPP=/path/to/godot-cpp bash godot/trains/native/build.sh
   godot --headless --path godot --import
   godot --path godot
   ```

4. Open the pull request and say what you tested.
5. Do not add game data, routes, trains or other copyrighted content to a
   pull request.

## Licence

The project uses the Anti-Capitalist Software License v1.4. See
[LICENSE](LICENSE). By sending a contribution you accept that it is licensed
under the same terms.
