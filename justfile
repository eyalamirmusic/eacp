build_dir := "build"
linux_host := "jamiepond@macprorack"
remote_dir := "projects/eacp-http-streamed-bodies"
linux_nix_shell := "~/projects/eacp-pr-batch-c/shell.nix"
http_groups := "HttpStreamedResponse HttpStreamingBody HttpServer HttpAsync HttpRequest HttpRedirect HttpResponseSize HttpTimeout HttpDownloadProgress"

configure:
    cmake -G Ninja -B {{build_dir}} -DCMAKE_BUILD_TYPE=Debug -DEACP_UNITY_BUILD=OFF

# Builds NetworkTests and runs each HTTP test group, stopping at the first that fails.
test-http groups=http_groups: configure
    cmake --build {{build_dir}} --target NetworkTests
    for group in {{groups}}; do {{build_dir}}/Tests/Network/NetworkTests --test-group "$group" || exit 1; done

# Copies this working tree to the Linux box and runs test-http there.
test-http-linux groups=http_groups:
    rsync -az --delete --exclude /build --exclude /.git ./ {{linux_host}}:{{remote_dir}}/
    ssh {{linux_host}} "bash -lc 'cd {{remote_dir}} && just test-http-in-nix-shell \"{{groups}}\"'"

# test-http inside the nix shell that has eacp's Linux build dependencies.
test-http-in-nix-shell groups=http_groups:
    nix-shell {{linux_nix_shell}} --run 'just test-http "{{groups}}"'

windows_host := "jamie@tamby-windows"

# Copies this working tree to the Windows box and compiles the network library and its tests there.
build-network-windows:
    COPYFILE_DISABLE=1 tar -czf - --exclude ./build --exclude ./.git . | ssh {{windows_host}} 'rm -rf {{remote_dir}} && mkdir -p {{remote_dir}} && tar -xzf - -C {{remote_dir}}'
    ssh {{windows_host}} 'cd {{remote_dir}} && cmake -B build -G "Visual Studio 18 2026" -DEACP_UNITY_BUILD=OFF && cmake --build build --config Debug --target NetworkTests'
