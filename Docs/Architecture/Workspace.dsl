workspace "Finals" "멀티플레이어 3인칭 슈팅 게임의 클라이언트와 전용 서버" {
    model {
        player = person "Player" "게임 클라이언트에서 캐릭터를 조작하고 경기에 참여한다."

        finals = softwareSystem "Finals" "2~4명이 참여하는 개인전(FFA)을 제공한다." {
            gameClient = container "Game Client" "입력을 처리하고 로컬 행동을 예측하며 게임 상태를 표현한다." "Unreal Engine, C++"
            dedicatedServer = container "Dedicated Server" "요청을 검증하고 게임 규칙을 적용해 게임 상태와 경기 결과를 확정한다." "Unreal Engine, C++"
        }

        player -> gameClient "캐릭터를 조작하고 경기에 참여한다."
        gameClient -> dedicatedServer "서버에 직접 접속하고 행동을 요청한다." "Unreal Engine Networking"
        dedicatedServer -> gameClient "필요한 게임 상태와 이벤트를 전달한다." "Unreal Engine Networking"
    }

    views {
        container finals "containers" {
            include *
            autoLayout lr
        }

        styles {
            element "Person" {
                shape Person
                background #23425E
                color #FFFFFF
            }
            element "Container" {
                shape RoundedBox
                background #116763
                color #FFFFFF
            }
        }
    }
}
