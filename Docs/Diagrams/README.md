# Finals 아키텍처 다이어그램

## 실행과 종료

Docker Desktop에서 Linux 컨테이너 엔진을 실행한 뒤 저장소 루트에서 Structurizr Local을 시작한다.

```sh
docker compose up -d structurizr
```

호스트의 `127.0.0.1`에만 포트를 공개한다. 다른 포트를 사용하려면 실행 전에 환경 변수 `STRUCTURIZR_PORT`를 설정하고 아래 링크의 포트도 바꾼다.

| 뷰 | 화살표의 의미 | PNG 파일 |
|---|---|---|
| [Level 1 — Overall System](http://127.0.0.1:8081/workspace/1/diagrams#OverallSystem) | User는 Game Client를 통해 게임을 플레이한다. 두 컨테이너 사이에는 행동 요청과 게임 상태·이벤트의 전달 방향을 표시한다. | `OverallSystem.png` |
| [Level 2 — Game Client](http://127.0.0.1:8081/workspace/1/diagrams#GameClient) | 내부 화살표는 의존하는 컴포넌트에서 의존 대상으로 향한다. 경계를 넘는 화살표는 사용자 입력과 서버 통신의 방향을 나타낸다. | `GameClient.png` |

작업을 마치면 저장소 루트에서 서비스를 종료한다.

```sh
docker compose down
```

## 모델과 배치 수정

[workspace.dsl](workspace.dsl)에서 요소, 관계, 스타일을 수정한다. User는 게임을 플레이하는 사람이고, Player는 입력을 처리하고 캐릭터를 제어하는 컴포넌트다. Game Client 뷰에서는 엔진의 기본 API를 통한 세부 참조를 생략한다.

저장소 루트에서 DSL을 검증한 후 브라우저를 새로고침한다.

```sh
docker compose run --rm structurizr validate -workspace workspace.dsl
```

연필 아이콘으로 편집기를 열어 요소와 연결선을 배치하고 **Save workspace**로 저장한다. 배치는 [workspace.json](workspace.json)에 남는다. 수동 배치를 유지하려면 뷰 키를 유지하고 `autoLayout`을 생략한다. 모델과 배치를 함께 변경했다면 두 파일을 함께 커밋한다.

## PNG 내보내기

뷰어에서 원하는 뷰를 선택하고 내보내기 메뉴를 연다. **Title/metadata**를 끄고 **Crop**을 켠 뒤 **Export as PNG**를 선택한다. 위 표의 파일명으로 이 디렉터리에 저장하고 [아키텍처 문서](../Architecture.md)에서 한글과 관계 라벨이 겹치지 않는지 확인한다.
