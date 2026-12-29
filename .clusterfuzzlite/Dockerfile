# SPDX-License-Identifier: BSD-3-Clause
#  Copyright (c) Bertrand Lebonnois and contributors.
#
#  This source code is licensed under the BSD-style license found in the
#  LICENSE file in the root directory of this source tree.

FROM gcr.io/oss-fuzz-base/base-builder:v1@sha256:58cefeca308a2c868dd9800d2e69dceab5f4ff13ad8585b95a65c0e44b187f89

COPY src $SRC/zxc/src
COPY include $SRC/zxc/include
COPY tests $SRC/zxc/tests
COPY .clusterfuzzlite/build.sh $SRC/build.sh

WORKDIR $SRC/zxc