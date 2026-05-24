.PHONY: all clean configure build run test

all: run

run: build
	./out/build/compressor

clean:
	rm -rf out
	rm -rf .cache
	rm *.bin

configure:
	mkdir -p out
	cmake -S . -B out/build \
		-D CMAKE_BUILD_TYPE=Debug \
		-D CMAKE_EXPORT_COMPILE_COMMANDS=true
	ln -sf ./out/build/compile_commands.json .

build: configure
	cd out/build && make

test: configure build
	cd out/build && ctest
