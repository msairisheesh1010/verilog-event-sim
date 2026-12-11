Each `*.v` here is a self-checking testbench and `*.expected` is its exact
expected output. `errors/*.v` must fail; the first line names the message.
Run with `bash scripts/run_tests.sh build/vsim` or `ctest --test-dir build`.
