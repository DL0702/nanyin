#!/usr/bin/env python3
"""生成 data/enwords.txt —— nysrf 英文模式的联想词表。

用法：
    pip install wordfreq
    python tools/build-enwords.py

产出：data/enwords.txt，格式 `word<TAB>value`，**按 value 降序**。
引擎（Engine::BuildEnglish）是顺序扫表、取前 N 个前缀命中，所以**文件顺序即优先级**。

数据来源 wordfreq：https://github.com/rspeer/wordfreq
    聚合维基百科 / 字幕 / 新闻 / 推特 / Reddit 等语料，包元数据标注 Apache-2.0
    （其数据由多来源聚合，各来源授权不一）。

为什么不用纯字幕词表（hermitdave/FrequencyWords）：那份日常口语很全，但几乎没有
技术词 —— 实测 82 个开发/数据库词缺 40 个。wordfreq 把覆盖补到 82/82。

三层处理：
  1. 取 wordfreq 词频靠前的词，只保留纯小写字母、长度 2~24；
  2. 丢掉 URL / 文件名噪声（www / http / jpg / exe …）—— 语料清洗不干净混进来的；
  3. 并入 TECH_TERMS（人工整理的技术词），并给它们 **zipf + TECH_BOOST** 的排序加成。
     加成而不是"堆到表尾"：堆表尾会让 kubernetes 排在 kubota 之后几十位，
     加成后它按"比同等罕见词更该出现"的位置落座 —— 常见词仍然压得住它。
"""
import io
import os
import re
import sys

try:
    from wordfreq import top_n_list, zipf_frequency
except ImportError:
    sys.exit('需要先安装 wordfreq：pip install wordfreq')

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'data', 'enwords.txt')

MIN_LEN, MAX_LEN = 2, 24
SCAN = 400000        # 从 wordfreq 取多少词来筛
MAX_WORDS = 150000   # 最终保留多少（不含人工技术词）
TECH_BOOST = 0.9     # 技术词的排序加成（zipf 单位，1.0 大约相当于"常见一档"）

# URL / 文件名 / 协议噪声
NOISE = set("""www http https ftp url uri com net org edu gov htm html xhtml php asp aspx
jsp cgi js json xml css rss atom jpg jpeg png gif bmp svg ico tif tiff webp pdf doc docx
xls xlsx ppt pptx zip rar tar gz bz2 7z exe dll so dylib msi apk iso img src href""".split())

# 人工整理的技术词。通用语料里罕见、程序员天天用，所以显式列出并给排序加成。
TECH_TERMS = """
api apis sdk sdks cli gui ui ux ide ide
database databases db dbs sql nosql mysql postgres postgresql sqlite mariadb mongodb
redis memcached elasticsearch cassandra dynamodb oracle cockroachdb clickhouse influxdb
schema schemas table tables column columns row rows index indexes indexing indexed
primary foreign key keys constraint constraints unique join joins inner outer left right
union intersect except view views materialized trigger triggers procedure procedures
function functions stored transaction transactions commit commits rollback rollbacks
savepoint atomicity consistency isolation durability acid normalization denormalize
migration migrations migrate seed seeds fixture fixtures backup backups restore
replication replica replicas shard shards sharding partition partitioning partitioned
cluster clusters pooling pool connection connections query queries queried statement
statements prepared cursor cursors deadlock deadlocks bottleneck throughput latency
cache caches caching cached invalidate invalidation eviction ttl warmup
orm entity entities relation relations relationship cardinality repository repositories
dao dto vo pojo model models active record
server servers client clients service services microservice microservices monolith
monolithic gateway gateways proxy proxies reverse load balancer balancing endpoint
endpoints rest restful graphql grpc soap webhook webhooks middleware handler handlers
controller controllers routing router routes dispatch dispatcher interceptor filter
queue queues broker message messages pubsub publish subscribe consumer producer
kafka rabbitmq mqtt amqp redis event events streaming stream streams batch batches
job jobs scheduler cron worker workers task tasks idempotent idempotency retry retries
backoff throttle throttling ratelimit circuit breaker fallback graceful degradation
deploy deploys deployed deployment deployments release releases rollout rollback
canary staging production prod dev test ci cd pipeline pipelines
build builds compile compiles compiler compilers compiled linkage linker make cmake
gradle maven npm yarn pnpm webpack vite rollup babel transpile transpiler bundler
artifact artifacts binary binaries package packages dependency dependencies lockfile
semver versioning changelog branch branches merge rebase cherry pick stash commit
push pull request review reviews diff patch fork clone upstream downstream remote
repository repositories git github gitlab bitbucket svn mercurial submodule
container containers docker dockerfile dockercompose compose kubernetes k8s helm
chart charts pod pods deployment statefulset daemonset namespace namespaces node nodes
cluster autoscaling orchestration orchestrator sidecar service mesh istio envoy
virtual machine hypervisor vm vms virtualization containerization image images
registry registries layer layers volume volumes configmap secret secrets
cloud clouds aws azure gcp aliyun serverless lambda saas paas iaas region regions
zone zones bucket buckets object storage blob blobs s3 ec2 vpc cdn edge
terraform ansible puppet chef vagrant provisioning infrastructure devops sre
linux unix windows macos kernel kernels shell bash zsh fish powershell terminal
command commands script scripts scripting systemd daemon daemons process processes
fork signal signals pipe pipes redirect descriptor
thread threads threading multithread concurrency concurrent parallel parallelism
async asynchronous synchronize await promise promises callback callbacks future futures
coroutine coroutines goroutine mutex semaphore lock locks locking spinlock deadlock
race condition atomic volatile barrier
algorithm algorithms complexity recursion recursive iteration iterative
sort sorting quicksort mergesort heapsort bubblesort search searching binary linear
hash hashing hashtable hashmap map maps dictionary dict set sets tree trees trie
graph graphs node edge edges vertex vertices traversal bfs dfs dijkstra
dynamic programming greedy backtracking divide conquer memoization
stack stacktrace heap queue deque linked list array arrays matrix matrices vector
string strings char character characters parse parsing parser tokenize tokenizer
lexer syntax grammar ast semantic bytecode interpreter runtime jit
garbage collection collector segfault memory pointer pointers reference references
allocation allocator malloc free leak leaks buffer buffers overflow underflow
exception exceptions error errors throw catch finally try assert assertion panic
debug debugging debugger breakpoint watch trace tracing span profile profiler
profiling benchmark benchmarks performance optimize optimized optimization refactor
refactoring refactored rewrite legacy debt clean code review lint linter format
formatter prettier eslint
test tests testing unittest unit integration regression smoke e2e mock
mocks stub stubs spy fixture coverage assertion assertions tdd bdd flaky
security secure authentication authorization authenticate authorize credential
credentials token tokens jwt oauth saml sso session sessions cookie cookies csrf xss
injection encrypt encrypts encrypted encryption decrypt decryption cipher
hash hashed salt password passwords hashing bcrypt certificate certificates tls ssl
firewall firewalls vpn vulnerability vulnerabilities exploit patched permission
permissions role roles acl rbac privilege privileges audit auditing sandbox
vault keystore rotation phishing ransomware malware
network networking socket sockets tcp udp ip ipv4 ipv6 dns dhcp http https ftp ssh
telnet protocol protocols packet packets bandwidth port ports subnet interface
interfaces loopback localhost hostname domain domains routing switch router nat
frontend backend fullstack web webapp website application app
html css javascript typescript js jsx tsx react vue angular svelte nextjs nuxt
nodejs deno bun express koa nest fastapi django flask spring springboot rails laravel
component components props state reducer store hooks lifecycle render rendering
dom event listener binding responsive layout flexbox grid animation transition
redux mobx zustand query ssr csr spa pwa seo
android ios swift kotlin java scala groovy csharp dotnet python ruby rails php golang
rust perl lua dart elixir erlang haskell clojure objectivec bash awk sed
json yaml toml xml ini csv tsv markdown protobuf avro parquet msgpack
logging log logs logger monitor monitoring metrics metric observability tracing
telemetry alert alerts alerting dashboard dashboards grafana prometheus kibana
sentry datadog apm incident oncall postmortem sla slo error budget
machine learning ml ai neural network networks deep learning model models training
train dataset datasets feature features label labels inference predict prediction
classifier regression clustering embedding embeddings transformer attention
gradient descent backpropagation epoch batch overfitting underfitting regularization
tensor vector matrix numpy pandas pytorch tensorflow keras sklearn llm prompt token
tokenizer finetune finetuning inference serving rag agent agents
bigdata hadoop spark hive flink etl warehouse lakehouse olap oltp columnar
linting linted pytest unittest jest mocha vitest junit tox mypy ruff flake8 pylint
black isort prettier eslint pip conda venv virtualenv pyenv poetry cargo crates
maven gradle npm npx pnpm yarn bundler homebrew apt yum dnf choco winget
"""


def curated_terms():
    out = []
    for w in TECH_TERMS.split():
        w = w.strip().lower()
        if w and re.match(r'^[a-z]+$', w) and MIN_LEN <= len(w) <= MAX_LEN:
            out.append(w)
    return out


def main():
    pat = re.compile(r'^[a-z]+$')
    picked, seen = [], set()
    for w in top_n_list('en', SCAN):
        if w in NOISE or w in seen:
            continue
        if not pat.match(w) or not (MIN_LEN <= len(w) <= MAX_LEN):
            continue
        seen.add(w)
        picked.append(w)
        if len(picked) >= MAX_WORDS:
            break

    tech = [w for w in curated_terms() if w not in seen]
    techset = set(curated_terms())

    # 一起排序：技术词额外加 TECH_BOOST 个 zipf（不是堆到表尾）
    allwords = picked + tech
    keyed = [(w, zipf_frequency(w, 'en') + (TECH_BOOST if w in techset else 0.0)) for w in allwords]
    keyed.sort(key=lambda kv: (-kv[1], kv[0]))

    with io.open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        f.write("""# nysrf 英文候选词表（英文模式下按前缀联想用）—— 由 tools/build-enwords.py 生成
# 数据来源：wordfreq —— https://github.com/rspeer/wordfreq
#   聚合语料：维基百科 / 字幕 / 新闻 / 推特 / Reddit 等（含技术、专业词汇）
#   授权：包元数据标注 Apache-2.0（其数据由多来源聚合，各来源授权不一）
# 生成方式：
#   1) wordfreq 词频前 %d 个词里取纯小写字母、长度 %d~%d，保留前 %d 个；
#   2) 丢掉 URL / 文件名噪声（www http jpg exe …）；
#   3) 并入 %d 个人工整理的技术词（开发/数据库/运维/网络/安全/算法/数据/ML），
#      排序时给它们 zipf+%.1f 的加成 —— 不堆表尾，按"比同等罕见的词更该出现"
#      的位置落座，常见词仍然压得住。
# 格式：word<TAB>value（value = zipf 词频 ×100000），按 value 降序；# 开头是注释。
""" % (SCAN, MIN_LEN, MAX_LEN, MAX_WORDS, len(tech), TECH_BOOST))
        for w, k in keyed:
            f.write('%s\t%d\n' % (w, max(int(round(k * 100000)), 1000)))

    print('wordfreq 词 %d + 技术词 %d = %d 词，%.0f KB'
          % (len(picked), len(tech), len(keyed), os.path.getsize(OUT) / 1024))
    print('抽查排序:')
    for p in ('kub', 'refac', 'datab', 'midd', 'obs', 'corou'):
        hits = [w for w, _ in keyed if w.startswith(p)][:5]
        print('  %-6s -> %s' % (p, ' '.join(hits)))


if __name__ == '__main__':
    main()
