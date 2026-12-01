# SPDX-License-Identifier: BSD-3-Clause
#  Copyright (c) Bertrand Lebonnois and contributors.
#
#  This source code is licensed under the BSD-style license found in the
#  LICENSE file in the root directory of this source tree.

FROM gcr.io/oss-fuzz-base/base-builder:v1@sha256:036f688603a7b11d4128d130af99beb83f492b791ff874d8567982e6e6b01601

COPY src $SRC/zxc/src
COPY include $SRC/zxc/include
COPY tests $SRC/zxc/tests
COPY .clusterfuzzlite/build.sh $SRC/build.sh

WORKDIR $SRC/zxc