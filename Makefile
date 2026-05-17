all:
	make configure && make build && make run

configure:
	cmake -S . -B out/build \
		-D CMAKE_BUILD_TYPE=Debug \
		-D CMAKE_EXPORT_COMPILE_COMMANDS=true
	ln -sf ./out/build/compile_commands.json .

build:
	cd out/build && make

run:
	./out/build/compressor

test:
	make configure && make build && cd out/build && ctest
