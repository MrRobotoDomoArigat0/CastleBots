# Convenience wrappers around the existing scripts.
# Cross-compile requires i686-w64-mingw32-g++ (see README.md).

.PHONY: all dll test clean

all: dll

dll:
	./build.sh

test: dll
	bash test/runall.sh

clean:
	rm -rf build out
	rm -f test/*.exe test/*.out test/*.log
